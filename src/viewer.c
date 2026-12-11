/* Elephant - picture viewer
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * - The window always fits on the screen (at most 90 % of it).
 * - A picture that fits is shown at its natural size, without resampling;
 *   a bigger one starts scaled down to fit.
 * - Mouse wheel: zoom around the pointer. Drag: move. Double click:
 *   switch between "fit" and 100 %. Keys: + - 0 (100 %) F (fit) Esc.
 * - The description (alt text) goes in a panel on the side, with its own
 *   scroll, so a long one never pushes the window off the screen.
 * - A post with several pictures opens them all in the same window: the
 *   arrows on the sides (or the ← → keys, or the buttons below) go from
 *   one to the next. Only the picture on screen is kept in memory; the
 *   others come from the disk cache when you go back.
 *
 * Memory: the picture is decoded in a worker thread, at most twice the
 * screen size (enough to zoom in), and kept once as a cairo surface; the
 * zoom is applied while painting, so no scaled copies are made.
 */
#include "common.h"
#include "viewer.h"
#include "app.h"
#include "net.h"
#include "theme.h"

#include <gdk/gdkkeysyms.h>
#include <math.h>

#define PANEL_W   280
#define ZOOM_STEP 1.25
#define ZOOM_MIN  0.05
#define ZOOM_MAX  8.0
#define ARROW_W   56          /* clickable zone of each side arrow */

typedef struct {
    char *url, *alt;
} Item;

typedef struct {
    GtkWidget *window, *area, *zoom_label;
    GtkWidget *alt_label, *count_label, *prev_btn, *next_btn;
    Item *items;
    int n, index;
    char *url, *alt;            /* of the picture on screen */
    guint gen;                  /* the download that counts */
    gboolean loading;
    int hover;                  /* -1 left arrow, 1 right arrow, 0 none */
    int refs;                   /* one for the window, one per download */
    cairo_surface_t *surface;   /* the picture, once */
    int w, h;
    double zoom, ox, oy;        /* scale and position of the picture */
    gboolean fit;               /* follow the window size */
    gboolean dragging, moved;
    double drag_x, drag_y;
} Viewer;

static void viewer_unref(Viewer *v)
{
    if (--v->refs == 0) {
        int i;
        if (v->surface)
            cairo_surface_destroy(v->surface);
        for (i = 0; i < v->n; i++) {
            g_free(v->items[i].url);
            g_free(v->items[i].alt);
        }
        g_free(v->items);
        g_free(v);
        elephant_trim_memory();
    }
}

/* ------------------------------------------------------------ geometry */

static void area_size(Viewer *v, int *aw, int *ah)
{
    GtkAllocation a;
    gtk_widget_get_allocation(v->area, &a);
    *aw = MAX(a.width, 1);
    *ah = MAX(a.height, 1);
}

static double fit_zoom(Viewer *v, int aw, int ah)
{
    /* never above 1: small pictures stay at their natural size */
    return MIN(1.0, MIN((double)aw / v->w, (double)ah / v->h));
}

/* Keeps the picture on screen: centered if it is smaller than the area,
 * otherwise without empty borders. */
static void clamp_offsets(Viewer *v)
{
    int aw, ah;
    double iw = v->w * v->zoom, ih = v->h * v->zoom;

    area_size(v, &aw, &ah);
    if (iw <= aw)
        v->ox = (aw - iw) / 2;
    else
        v->ox = CLAMP(v->ox, aw - iw, 0);
    if (ih <= ah)
        v->oy = (ah - ih) / 2;
    else
        v->oy = CLAMP(v->oy, ah - ih, 0);
    /* whole pixels: at 100 % the picture is copied, never resampled */
    v->ox = floor(v->ox + .5);
    v->oy = floor(v->oy + .5);
}

static void update_label(Viewer *v)
{
    char *t = v->loading ? g_strdup(_("Loading…"))
            : g_strdup_printf("%d %%  \xc2\xb7  %d \xc3\x97 %d", (int)(v->zoom * 100 + .5),
                              v->w, v->h);
    gtk_label_set_text(GTK_LABEL(v->zoom_label), t);
    g_free(t);
}

/* New zoom keeping the picture point under (px, py) in place. */
static void zoom_at(Viewer *v, double z, double px, double py)
{
    double ix, iy;

    z = CLAMP(z, ZOOM_MIN, ZOOM_MAX);
    /* snap to 100 % when passing near it */
    if (fabs(z - 1.0) < 0.06)
        z = 1.0;
    ix = (px - v->ox) / v->zoom;
    iy = (py - v->oy) / v->zoom;
    v->zoom = z;
    v->ox = px - ix * z;
    v->oy = py - iy * z;
    v->fit = FALSE;
    clamp_offsets(v);
    update_label(v);
    gtk_widget_queue_draw(v->area);
}

static void zoom_center(Viewer *v, double z)
{
    int aw, ah;
    area_size(v, &aw, &ah);
    zoom_at(v, z, aw / 2.0, ah / 2.0);
}

static void set_fit(Viewer *v)
{
    int aw, ah;
    area_size(v, &aw, &ah);
    v->fit = TRUE;
    v->zoom = fit_zoom(v, aw, ah);
    clamp_offsets(v);
    update_label(v);
    gtk_widget_queue_draw(v->area);
}

/* ------------------------------------------------------------- drawing */

static gboolean area_expose(GtkWidget *w, GdkEventExpose *ev, gpointer data)
{
    Viewer *v = data;
    cairo_t *cr = gdk_cairo_create(gtk_widget_get_window(w));
    GtkAllocation a;

    gtk_widget_get_allocation(w, &a);
    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);
    cairo_set_source_rgb(cr, 0.13, 0.13, 0.14);   /* neutral dark background */
    cairo_paint(cr);
    if (v->surface) {
        cairo_pattern_t *pat;
        cairo_translate(cr, v->ox, v->oy);
        cairo_scale(cr, v->zoom, v->zoom);
        cairo_set_source_surface(cr, v->surface, 0, 0);
        pat = cairo_get_source(cr);
        /* 100 %: pixels copied as they are; while dragging: fast */
        cairo_pattern_set_filter(pat, v->zoom == 1.0 ? CAIRO_FILTER_NEAREST
                                      : v->dragging ? CAIRO_FILTER_FAST
                                      : CAIRO_FILTER_GOOD);
        cairo_rectangle(cr, 0, 0, v->w, v->h);
        cairo_fill(cr);
        cairo_identity_matrix(cr);
    }
    /* the arrows of a gallery: a round button on each side */
    if (v->n > 1) {
        int side;
        for (side = -1; side <= 1; side += 2) {
            gboolean can = side < 0 ? v->index > 0 : v->index < v->n - 1;
            double cx = side < 0 ? ARROW_W / 2.0 : a.width - ARROW_W / 2.0;
            double cy = a.height / 2.0;
            if (!can)
                continue;
            cairo_new_path(cr);
            cairo_arc(cr, cx, cy, 20, 0, 2 * G_PI);
            cairo_set_source_rgba(cr, 0, 0, 0, v->hover == side ? 0.75 : 0.45);
            cairo_fill(cr);
            cairo_set_source_rgba(cr, 1, 1, 1, v->hover == side ? 1.0 : 0.85);
            cairo_set_line_width(cr, 3);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
            cairo_move_to(cr, cx + side * -3, cy - 9);
            cairo_line_to(cr, cx + side * 5, cy);
            cairo_line_to(cr, cx + side * -3, cy + 9);
            cairo_stroke(cr);
        }
    }
    cairo_destroy(cr);
    return TRUE;
}

static void area_allocated(GtkWidget *w, GtkAllocation *a, gpointer data)
{
    Viewer *v = data;
    (void)w;
    (void)a;
    if (!v->surface)
        return;
    if (v->fit) {
        v->zoom = fit_zoom(v, a->width, a->height);
        update_label(v);
    }
    clamp_offsets(v);
}

/* -------------------------------------------------------------- events */

static void set_cursor(Viewer *v, GdkCursorType t)
{
    GdkWindow *win = gtk_widget_get_window(v->area);
    GdkCursor *c = gdk_cursor_new(t);
    if (win)
        gdk_window_set_cursor(win, c);
    gdk_cursor_unref(c);
}

static gboolean area_scroll(GtkWidget *w, GdkEventScroll *ev, gpointer data)
{
    Viewer *v = data;
    (void)w;
    if (ev->direction == GDK_SCROLL_UP)
        zoom_at(v, v->zoom * ZOOM_STEP, ev->x, ev->y);
    else if (ev->direction == GDK_SCROLL_DOWN)
        zoom_at(v, v->zoom / ZOOM_STEP, ev->x, ev->y);
    return TRUE;
}

/* Which arrow is at x: -1 left, 1 right, 0 none. */
static int arrow_at(Viewer *v, double x)
{
    GtkAllocation a;
    if (v->n < 2)
        return 0;
    gtk_widget_get_allocation(v->area, &a);
    if (x < ARROW_W && v->index > 0)
        return -1;
    if (x > a.width - ARROW_W && v->index < v->n - 1)
        return 1;
    return 0;
}

static void go_to(Viewer *v, int index);

static gboolean area_press(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    Viewer *v = data;
    int arrow;
    (void)w;
    if (ev->button != 1)
        return FALSE;
    gtk_widget_grab_focus(v->area);
    arrow = arrow_at(v, ev->x);
    if (arrow && ev->type == GDK_BUTTON_PRESS) {
        go_to(v, v->index + arrow);
        return TRUE;
    }
    if (arrow)
        return TRUE;   /* the second click of a fast double click */
    if (ev->type == GDK_2BUTTON_PRESS) {
        /* double click: fit <-> 100 % at the pointer */
        if (v->fit && v->zoom < 1.0)
            zoom_at(v, 1.0, ev->x, ev->y);
        else
            set_fit(v);
        return TRUE;
    }
    v->dragging = TRUE;
    v->moved = FALSE;
    v->drag_x = ev->x;
    v->drag_y = ev->y;
    set_cursor(v, GDK_FLEUR);
    return TRUE;
}

static gboolean area_motion(GtkWidget *w, GdkEventMotion *ev, gpointer data)
{
    Viewer *v = data;
    (void)w;
    if (!v->dragging) {
        int h = arrow_at(v, ev->x);
        if (h != v->hover) {
            v->hover = h;
            gtk_widget_queue_draw(v->area);
        }
        return FALSE;
    }
    v->ox += ev->x - v->drag_x;
    v->oy += ev->y - v->drag_y;
    v->drag_x = ev->x;
    v->drag_y = ev->y;
    v->moved = TRUE;
    clamp_offsets(v);
    gtk_widget_queue_draw(v->area);
    return TRUE;
}

static gboolean area_leave(GtkWidget *w, GdkEventCrossing *ev, gpointer data)
{
    Viewer *v = data;
    (void)w;
    (void)ev;
    if (v->hover) {
        v->hover = 0;
        gtk_widget_queue_draw(v->area);
    }
    return FALSE;
}

static gboolean area_release(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    Viewer *v = data;
    (void)w;
    if (ev->button != 1 || !v->dragging)
        return FALSE;
    v->dragging = FALSE;
    set_cursor(v, GDK_LEFT_PTR);
    gtk_widget_queue_draw(v->area);   /* repaint with the good filter */
    return TRUE;
}

static gboolean key_pressed(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
    Viewer *v = data;
    switch (ev->keyval) {
    case GDK_Escape:
        gtk_widget_destroy(w);
        return TRUE;
    case GDK_plus: case GDK_equal: case GDK_KP_Add:
        zoom_center(v, v->zoom * ZOOM_STEP);
        return TRUE;
    case GDK_minus: case GDK_KP_Subtract:
        zoom_center(v, v->zoom / ZOOM_STEP);
        return TRUE;
    case GDK_0: case GDK_1: case GDK_KP_0: case GDK_KP_1:
        zoom_center(v, 1.0);
        return TRUE;
    case GDK_f: case GDK_F:
        set_fit(v);
        return TRUE;
    case GDK_Left: case GDK_Page_Up: case GDK_BackSpace:
        go_to(v, v->index - 1);
        return TRUE;
    case GDK_Right: case GDK_Page_Down: case GDK_space:
        go_to(v, v->index + 1);
        return TRUE;
    case GDK_Home:
        go_to(v, 0);
        return TRUE;
    case GDK_End:
        go_to(v, v->n - 1);
        return TRUE;
    }
    return FALSE;
}

static void prev_clicked(GtkButton *b, gpointer data)
{
    Viewer *v = data;
    (void)b;
    go_to(v, v->index - 1);
}

static void next_clicked(GtkButton *b, gpointer data)
{
    Viewer *v = data;
    (void)b;
    go_to(v, v->index + 1);
}

static void fit_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    set_fit(data);
}

static void natural_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    zoom_center(data, 1.0);
}

static void open_clicked(GtkButton *b, gpointer data)
{
    Viewer *v = data;
    (void)b;
    app_open_link(v->url);
}

static void viewer_destroyed(GtkWidget *w, gpointer data)
{
    Viewer *v = data;
    (void)w;
    v->window = NULL;
    viewer_unref(v);
}

/* The description, the "2 / 4" and the arrows for the picture on screen. */
static void update_item(Viewer *v)
{
    if (v->alt_label)
        gtk_label_set_text(GTK_LABEL(v->alt_label),
                           v->alt && *v->alt ? v->alt : _("This picture has no description."));
    if (v->count_label) {
        char *t = g_strdup_printf("%d / %d", v->index + 1, v->n);
        gtk_label_set_text(GTK_LABEL(v->count_label), t);
        g_free(t);
        gtk_widget_set_sensitive(v->prev_btn, v->index > 0);
        gtk_widget_set_sensitive(v->next_btn, v->index < v->n - 1);
    }
    if (v->window) {
        char *t = v->n > 1 ? g_strdup_printf(_("Picture %d of %d"), v->index + 1, v->n)
                           : g_strdup(_("Picture"));
        gtk_window_set_title(GTK_WINDOW(v->window), t);
        g_free(t);
    }
}

/* ------------------------------------------------------------- building */

static GtkWidget *small_button(const char *label, const char *tip, GCallback cb, gpointer v)
{
    GtkWidget *b = gtk_button_new_with_mnemonic(label);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    g_signal_connect(b, "clicked", cb, v);
    return b;
}

static void build_window(Viewer *v)
{
    GdkScreen *scr = gtk_window_get_screen(app_window());
    int sw = gdk_screen_get_width(scr), sh = gdk_screen_get_height(scr);
    gboolean has_alt = FALSE;
    int i;
    int panel;
    int max_w = sw * 9 / 10, max_h = sh * 9 / 10 - 40;   /* 40: bottom bar */
    double z;
    int win_w, win_h;
    GtkWidget *vbox, *hbox, *bar, *b;

    for (i = 0; i < v->n; i++)
        if (v->items[i].alt && *v->items[i].alt)
            has_alt = TRUE;
    panel = has_alt ? PANEL_W + 12 : 0;
    z = fit_zoom(v, max_w - panel, max_h);
    win_w = MAX((int)ceil(v->w * z) + panel, 380);
    win_h = MAX((int)ceil(v->h * z), 240) + 40;
    if (v->n > 1) {
        /* a gallery: a size that suits the others too */
        win_w = MAX(win_w, MIN(max_w, 900));
        win_h = MAX(win_h, MIN(max_h + 40, 700));
    }

    v->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(v->window), _("Picture"));
    gtk_window_set_transient_for(GTK_WINDOW(v->window), app_window());
    gtk_window_set_destroy_with_parent(GTK_WINDOW(v->window), TRUE);
    gtk_window_set_position(GTK_WINDOW(v->window), GTK_WIN_POS_CENTER);
    gtk_window_set_default_size(GTK_WINDOW(v->window), MIN(win_w, sw * 9 / 10),
                                MIN(win_h, sh * 9 / 10));
    theme_apply_to(v->window);

    vbox = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(v->window), vbox);
    hbox = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, TRUE, TRUE, 0);

    v->area = gtk_drawing_area_new();
    gtk_widget_set_size_request(v->area, 120, 120);
    gtk_widget_set_can_focus(v->area, TRUE);
    gtk_widget_add_events(v->area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                                   GDK_POINTER_MOTION_MASK | GDK_SCROLL_MASK);
    g_signal_connect(v->area, "expose-event", G_CALLBACK(area_expose), v);
    g_signal_connect(v->area, "size-allocate", G_CALLBACK(area_allocated), v);
    g_signal_connect(v->area, "scroll-event", G_CALLBACK(area_scroll), v);
    g_signal_connect(v->area, "button-press-event", G_CALLBACK(area_press), v);
    g_signal_connect(v->area, "motion-notify-event", G_CALLBACK(area_motion), v);
    g_signal_connect(v->area, "button-release-event", G_CALLBACK(area_release), v);
    gtk_box_pack_start(GTK_BOX(hbox), v->area, TRUE, TRUE, 0);

    /* the description, on the side, with its own scroll */
    if (has_alt) {
        GtkWidget *side = gtk_vbox_new(FALSE, 6);
        GtkWidget *title = gtk_label_new(NULL);
        GtkWidget *sc = gtk_scrolled_window_new(NULL, NULL);
        GtkWidget *text = gtk_label_new(NULL);
        GtkWidget *pad = gtk_alignment_new(0, 0, 1, 1);

        gtk_label_set_markup(GTK_LABEL(title), _("<b>Description</b>"));
        gtk_misc_set_alignment(GTK_MISC(title), 0, 0.5);
        gtk_label_set_line_wrap(GTK_LABEL(text), TRUE);
        gtk_label_set_line_wrap_mode(GTK_LABEL(text), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_selectable(GTK_LABEL(text), TRUE);
        gtk_misc_set_alignment(GTK_MISC(text), 0, 0);
        gtk_widget_set_size_request(text, PANEL_W - 30, -1);
        v->alt_label = text;
        gtk_alignment_set_padding(GTK_ALIGNMENT(pad), 4, 4, 6, 6);
        gtk_container_add(GTK_CONTAINER(pad), text);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER,
                                       GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(sc), pad);
        gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(sc))),
                                     GTK_SHADOW_NONE);
        gtk_container_set_border_width(GTK_CONTAINER(side), 8);
        gtk_box_pack_start(GTK_BOX(side), title, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(side), sc, TRUE, TRUE, 0);
        gtk_widget_set_size_request(side, PANEL_W, -1);
        gtk_box_pack_start(GTK_BOX(hbox), side, FALSE, FALSE, 0);
    }

    bar = gtk_hbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(bar), 6);
    v->zoom_label = gtk_label_new("");
    gtk_widget_set_tooltip_text(v->zoom_label,
        _("Mouse wheel: zoom. Drag: move. Double click: fit / 100 %."));
    gtk_box_pack_start(GTK_BOX(bar), v->zoom_label, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(bar), small_button(_("_Fit"), _("Fit in the window (F)"),
                                                  G_CALLBACK(fit_clicked), v), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(bar), small_button(_("_100 %"), _("Natural size (0)"),
                                                  G_CALLBACK(natural_clicked), v), FALSE, FALSE, 0);
    if (v->n > 1) {
        v->prev_btn = small_button("\xe2\x80\xb9", _("Previous picture (\xe2\x86\x90)"),
                                   G_CALLBACK(prev_clicked), v);
        v->count_label = gtk_label_new("");
        v->next_btn = small_button("\xe2\x80\xba", _("Next picture (\xe2\x86\x92)"),
                                   G_CALLBACK(next_clicked), v);
        gtk_box_pack_start(GTK_BOX(bar), gtk_vseparator_new(), FALSE, FALSE, 4);
        gtk_box_pack_start(GTK_BOX(bar), v->prev_btn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(bar), v->count_label, FALSE, FALSE, 4);
        gtk_box_pack_start(GTK_BOX(bar), v->next_btn, FALSE, FALSE, 0);
    }
    b = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect_swapped(b, "clicked", G_CALLBACK(gtk_widget_destroy), v->window);
    gtk_box_pack_end(GTK_BOX(bar), b, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bar), small_button(_("_Open in browser"), v->url,
                                                G_CALLBACK(open_clicked), v), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), bar, FALSE, FALSE, 0);

    g_signal_connect(v->window, "key-press-event", G_CALLBACK(key_pressed), v);
    gtk_widget_add_events(v->area, GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(v->area, "leave-notify-event", G_CALLBACK(area_leave), v);
    g_signal_connect(v->window, "destroy", G_CALLBACK(viewer_destroyed), v);

    v->fit = TRUE;
    v->zoom = z;
    update_label(v);
    update_item(v);
    gtk_widget_show_all(v->window);
    /* the picture takes the focus (keys work, and the description is not
     * shown all selected) */
    gtk_widget_grab_focus(v->area);
}

typedef struct {
    Viewer *v;
    guint gen;
} Load;

/* The picture arrived: keep it as one cairo surface; the first one opens
 * the window, the next ones replace it. */
static void image_loaded(GdkPixbuf *pb, gpointer data)
{
    Load *ld = data;
    Viewer *v = ld->v;
    gboolean current = ld->gen == v->gen;
    gboolean first = v->surface == NULL && !v->window;

    g_free(ld);
    if (!current || (!first && !v->window)) {
        viewer_unref(v);   /* an older download, or the window was closed */
        return;
    }
    v->loading = FALSE;
    if (!pb) {
        app_status(_("Could not load the picture."));
        if (!first)
            update_label(v);
        viewer_unref(v);
        return;
    }
    if (v->surface)
        cairo_surface_destroy(v->surface);
    v->w = gdk_pixbuf_get_width(pb);
    v->h = gdk_pixbuf_get_height(pb);
    v->surface = cairo_image_surface_create(
        gdk_pixbuf_get_has_alpha(pb) ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24, v->w, v->h);
    {
        cairo_t *cr = cairo_create(v->surface);
        gdk_cairo_set_source_pixbuf(cr, pb, 0, 0);
        cairo_paint(cr);
        cairo_destroy(cr);
    }
    app_status("%s", "");
    if (first) {
        build_window(v);   /* the download's reference goes to the window */
        return;
    }
    set_fit(v);
    update_item(v);
    viewer_unref(v);
    elephant_trim_memory();
}

static void load(Viewer *v)
{
    GdkScreen *scr = gtk_window_get_screen(app_window());
    Load *ld = g_new0(Load, 1);

    v->url = v->items[v->index].url;
    v->alt = v->items[v->index].alt;
    v->gen++;
    v->loading = TRUE;
    ld->v = v;
    ld->gen = v->gen;
    v->refs++;
    if (v->window) {
        update_label(v);
        update_item(v);
    } else {
        app_status(_("Loading the picture…"));
    }
    /* Up to twice the screen: room to zoom in without keeping a huge
     * photo in memory. Smaller pictures arrive as they are. */
    net_image(v->url, gdk_screen_get_width(scr) * 2, gdk_screen_get_height(scr) * 2,
              image_loaded, ld);
}

static void go_to(Viewer *v, int index)
{
    if (index < 0 || index >= v->n || index == v->index)
        return;
    v->index = index;
    v->hover = 0;
    load(v);
}

void viewer_show_gallery(const char *const *urls, const char *const *alts, int n, int start)
{
    Viewer *v;
    int i;

    if (n < 1)
        return;
    v = g_new0(Viewer, 1);
    v->items = g_new0(Item, n);
    for (i = 0; i < n; i++) {
        v->items[i].url = g_strdup(urls[i]);
        v->items[i].alt = g_strdup(alts ? alts[i] : NULL);
    }
    v->n = n;
    v->index = CLAMP(start, 0, n - 1);
    v->refs = 0;
    load(v);
}

void viewer_show(const char *url, const char *alt_text)
{
    viewer_show_gallery(&url, &alt_text, 1, 0);
}
