/* Elephant - one post
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * A post is plain GTK2 widgets: an avatar, wrapped GtkLabels with Pango
 * markup (links are clickable through "activate-link") and thumbnails.
 * Pictures are fetched and scaled in worker threads.
 *
 * Two looks:
 *  - classic: flat, posts separated by a line;
 *  - styled: each post on a rounded card drawn with cairo while painting
 *    (no extra buffers), and avatars with rounded corners (shared between
 *    posts, so they cost one small picture per person).
 */
#include "common.h"
#include "post.h"
#include "account.h"
#include "app.h"
#include "config.h"
#include "emoji.h"
#include "html.h"
#include "net.h"
#include "theme.h"
#include "viewer.h"

#include <math.h>
#include <string.h>

#define THUMB_ONE_W   260
#define THUMB_ONE_H   180
#define THUMB_MANY_W  140
#define THUMB_MANY_H  100
#define CARD_PAD      10    /* inside the card */
#define CARD_MARGIN   5     /* around the card */
#define CARD_RADIUS   8
#define AVATAR_RADIUS 6

/* Links that act inside Elephant instead of opening the browser. */
#define URI_TRANSLATE "elephant:translate"

/* The labels get less room on a card than in a classic post. */
static int label_width(int text_width)
{
    return view_get() == VIEW_STYLED ? text_width - 2 * (CARD_PAD + CARD_MARGIN) + 12
                                     : text_width;
}

/* ------------------------------------------------------------ helpers */

static void rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r)
{
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

static void pixbuf_to_image(GdkPixbuf *pb, gpointer data)
{
    GtkWidget *img = data;
    if (pb) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(img), pb);
        gtk_widget_set_size_request(img, -1, -1);
    }
    g_object_unref(img);   /* reference taken when the download started */
}

static void load_into(GtkWidget *img, const char *url, int w, int h)
{
    net_image(url, w, h, pixbuf_to_image, g_object_ref(img));
}

/* A copy of the picture with rounded, transparent corners. */
static GdkPixbuf *round_corners(GdkPixbuf *src, double r)
{
    int w = gdk_pixbuf_get_width(src), h = gdk_pixbuf_get_height(src);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(s);
    GdkPixbuf *dst = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w, h);
    guchar *sp, *dp = gdk_pixbuf_get_pixels(dst);
    int sstride, dstride = gdk_pixbuf_get_rowstride(dst), x, y;

    rounded_rect(cr, 0, 0, w, h, r);
    cairo_clip(cr);
    gdk_cairo_set_source_pixbuf(cr, src, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(s);

    /* cairo keeps premultiplied ARGB in native endianness */
    sp = cairo_image_surface_get_data(s);
    sstride = cairo_image_surface_get_stride(s);
    for (y = 0; y < h; y++) {
        guint32 *row = (guint32 *)(sp + y * sstride);
        guchar *d = dp + y * dstride;
        for (x = 0; x < w; x++) {
            guint32 p = row[x];
            guint a = p >> 24;
            d[0] = a ? (guchar)((((p >> 16) & 0xff) * 255 + a / 2) / a) : 0;
            d[1] = a ? (guchar)((((p >> 8) & 0xff) * 255 + a / 2) / a) : 0;
            d[2] = a ? (guchar)(((p & 0xff) * 255 + a / 2) / a) : 0;
            d[3] = (guchar)a;
            d += 4;
        }
    }
    cairo_surface_destroy(s);
    return dst;
}

/* Avatars repeat a lot (the same people post many times), so the decoded
 * picture is shared: the table maps key -> pixbuf without owning it and
 * forgets the entry when the last GtkImage drops the pixbuf. The key
 * includes the look, because styled avatars have rounded corners. */
static GHashTable *avatar_cache;

typedef struct {
    GtkWidget *img;
    char *key;
} AvatarReq;

static void avatar_gone(gpointer key, GObject *where)
{
    (void)where;
    g_hash_table_remove(avatar_cache, key);
}

static void avatar_loaded(GdkPixbuf *pb, gpointer data)
{
    AvatarReq *r = data;

    if (pb) {
        GdkPixbuf *have = g_hash_table_lookup(avatar_cache, r->key);
        if (have) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(r->img), have);
        } else {
            GdkPixbuf *use = r->key[0] == 'r' ? round_corners(pb, AVATAR_RADIUS)
                                              : g_object_ref(pb);
            char *key = g_strdup(r->key);
            g_hash_table_insert(avatar_cache, key, use);
            g_object_weak_ref(G_OBJECT(use), avatar_gone, key);
            gtk_image_set_from_pixbuf(GTK_IMAGE(r->img), use);
            g_object_unref(use);   /* the GtkImage keeps it alive */
        }
    }
    g_object_unref(r->img);
    g_free(r->key);
    g_free(r);
}

static void load_avatar(GtkWidget *img, const char *url)
{
    GdkPixbuf *pb;
    AvatarReq *r;
    char *key;

    if (!avatar_cache)
        avatar_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    if (!url || !*url)
        return;
    key = g_strconcat(view_get() == VIEW_STYLED ? "r " : "s ", url, NULL);
    pb = g_hash_table_lookup(avatar_cache, key);
    if (pb) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(img), pb);
        g_free(key);
        return;
    }
    r = g_new0(AvatarReq, 1);
    r->img = g_object_ref(img);
    r->key = key;
    net_image(url, POST_AVATAR_SIZE, POST_AVATAR_SIZE, avatar_loaded, r);
}

static void track_label(GtkWidget *post, GtkWidget *label)
{
    GSList *l = g_object_steal_data(G_OBJECT(post), "labels");
    l = g_slist_prepend(l, label);
    g_object_set_data_full(G_OBJECT(post), "labels", l, (GDestroyNotify)g_slist_free);
}

static gboolean link_activated(GtkLabel *l, const char *uri, gpointer data);

static GtkWidget *wrapped_label(GtkWidget *post, const char *markup, int width)
{
    GtkWidget *w = gtk_label_new(NULL);
    char *m = emoji_markup(markup);
    gtk_label_set_markup(GTK_LABEL(w), m);
    g_free(m);
    gtk_label_set_line_wrap(GTK_LABEL(w), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(w), PANGO_WRAP_WORD_CHAR);
    gtk_misc_set_alignment(GTK_MISC(w), 0, 0);
    gtk_widget_set_size_request(w, label_width(width), -1);
    g_signal_connect(w, "activate-link", G_CALLBACK(link_activated), NULL);
    track_label(post, w);
    return w;
}

/* "5m", "3h", "2d" or a date; tooltip gets the full local time. */
static char *relative_time(const char *iso, char **full)
{
    GDateTime *dt, *now;
    GTimeSpan d;
    char *r;

    *full = NULL;
    dt = iso ? g_date_time_new_from_iso8601(iso, NULL) : NULL;
    if (!dt)
        return g_strdup("");
    {
        GDateTime *local = g_date_time_to_local(dt);
        *full = g_date_time_format(local, "%Y-%m-%d %H:%M");
        g_date_time_unref(local);
    }
    now = g_date_time_new_now_utc();
    d = g_date_time_difference(now, dt) / G_TIME_SPAN_SECOND;
    g_date_time_unref(now);
    g_date_time_unref(dt);

    if (d < 60)
        r = g_strdup(_("now"));
    else if (d < 3600)
        r = g_strdup_printf(_("%ldm"), (long)(d / 60));
    else if (d < 86400)
        r = g_strdup_printf(_("%ldh"), (long)(d / 3600));
    else if (d < 30 * 86400)
        r = g_strdup_printf(_("%ldd"), (long)(d / 86400));
    else
        r = g_strndup(*full, 10);
    return r;
}

/* ---------------------------------------------------------- translation */

/* The language of the interface, e.g. "es" for es_UY.UTF-8. */
static const char *ui_language(void)
{
    static char lang[8];
    if (!lang[0]) {
        const char *l = g_get_language_names()[0];
        if (!l || strcmp(l, "C") == 0 || strcmp(l, "POSIX") == 0)
            l = "en";
        g_strlcpy(lang, l, 3);
    }
    return lang;
}

/* Mastodon translates public and unlisted posts in another language. */
static gboolean can_translate(const Status *s)
{
    return s->language && *s->language && s->id &&
           g_ascii_strncasecmp(s->language, ui_language(), 2) != 0 &&
           s->visibility && (strcmp(s->visibility, "public") == 0 ||
                             strcmp(s->visibility, "unlisted") == 0);
}

static void set_footer(GtkWidget *footer, gboolean translated)
{
    const char *base = g_object_get_data(G_OBJECT(footer), "footer-base");
    char *m;

    if (g_object_get_data(G_OBJECT(footer), "content-label"))
        m = g_strdup_printf("<small>%s    <a href=\"" URI_TRANSLATE "\">%s</a></small>",
                            base, translated ? _("Show original") : _("Translate"));
    else
        m = g_strdup_printf("<small>%s</small>", base);
    gtk_label_set_markup(GTK_LABEL(footer), m);
    g_free(m);
}

typedef struct {
    GtkWidget *footer, *content;
} TrReq;

static void translated(NetResp *r, gpointer data)
{
    TrReq *t = data;
    char *content = r->error ? NULL : api_get_string(r->body, "content");

    if (content) {
        char *lang = api_get_string(r->body, "detected_source_language");
        char *prov = api_get_string(r->body, "provider");
        char *markup = html_to_pango(content);
        char *note_text = g_strdup_printf(_("Translated from %s with %s"),
                                          lang ? lang : "?", prov ? prov : "?");
        char *note_esc = g_markup_escape_text(note_text, -1);
        char *full = g_strdup_printf("%s\n\n<small><span foreground=\"%s\"><i>%s</i></span></small>",
                                     markup, theme_secondary(), note_esc);

        {
            char *em = emoji_markup(full);
            gtk_label_set_markup(GTK_LABEL(t->content), em);
            g_free(em);
        }
        g_object_set_data(G_OBJECT(t->footer), "translated", GINT_TO_POINTER(1));
        set_footer(t->footer, TRUE);
        g_free(full);
        g_free(note_esc);
        g_free(note_text);
        g_free(markup);
        g_free(lang);
        g_free(prov);
        g_free(content);
    } else {
        char *m = api_error_message(r);
        app_status(_("Could not translate: %s"), m);
        g_free(m);
        set_footer(t->footer, FALSE);
    }
    g_object_unref(t->footer);
    g_object_unref(t->content);
    g_free(t);
}

static void toggle_translation(GtkWidget *footer)
{
    GtkWidget *content = g_object_get_data(G_OBJECT(footer), "content-label");
    Account *acc = app_account();
    TrReq *t;
    char *url;

    if (!content)
        return;
    if (g_object_get_data(G_OBJECT(footer), "translated")) {
        char *em = emoji_markup(g_object_get_data(G_OBJECT(content), "original"));
        gtk_label_set_markup(GTK_LABEL(content), em);
        g_free(em);
        g_object_set_data(G_OBJECT(footer), "translated", NULL);
        set_footer(footer, FALSE);
        return;
    }
    if (!acc)
        return;
    {
        char *m = g_strdup_printf("<small>%s    %s</small>",
                                  (char *)g_object_get_data(G_OBJECT(footer), "footer-base"),
                                  _("Translating…"));
        gtk_label_set_markup(GTK_LABEL(footer), m);
        g_free(m);
    }
    t = g_new0(TrReq, 1);
    t->footer = g_object_ref(footer);
    t->content = g_object_ref(content);
    url = g_strdup_printf("%s/api/v1/statuses/%s/translate", acc->instance,
                          (char *)g_object_get_data(G_OBJECT(footer), "status-id"));
    net_request("POST", url, acc->token, NULL, translated, t);
    g_free(url);
}

static gboolean link_activated(GtkLabel *l, const char *uri, gpointer data)
{
    (void)data;
    if (strcmp(uri, URI_TRANSLATE) == 0)
        toggle_translation(GTK_WIDGET(l));
    else
        app_open_link(uri);
    return TRUE;
}

/* ------------------------------------------------------------- media */

static void open_media(const Media *m)
{
    if (strcmp(m->type, "image") == 0)
        viewer_show(m->url, m->description);
    else if (strcmp(m->type, "video") == 0 || strcmp(m->type, "gifv") == 0 ||
             strcmp(m->type, "audio") == 0)
        app_play_media(m->url);
    else
        app_open_link(m->url);
}

static gboolean media_clicked(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    (void)w;
    if (ev->button != 1)
        return FALSE;
    open_media(data);
    return TRUE;
}

static void media_button_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    open_media(data);
}

static Media *media_copy(const Media *m)
{
    Media *c = g_new0(Media, 1);
    c->type = g_strdup(m->type);
    c->url = g_strdup(m->url);
    c->preview_url = g_strdup(m->preview_url);
    c->description = g_strdup(m->description);
    return c;
}

static void media_free(gpointer p)
{
    Media *m = p;
    g_free(m->type);
    g_free(m->url);
    g_free(m->preview_url);
    g_free(m->remote_url);
    g_free(m->description);
    g_free(m);
}

static const char *media_badge(const char *type)
{
    if (strcmp(type, "video") == 0) return _("\xe2\x96\xb6 Video");
    if (strcmp(type, "gifv") == 0)  return _("\xe2\x96\xb6 GIF");
    if (strcmp(type, "audio") == 0) return _("\xe2\x99\xaa Audio");
    if (strcmp(type, "image") == 0) return _("Picture");
    return _("Attachment");
}

/* Starts downloading the thumbnails of a media box. */
static void load_thumbs(GtkWidget *box)
{
    GList *children = gtk_container_get_children(GTK_CONTAINER(box)), *l;
    int w = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(box), "thumb-w"));
    int h = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(box), "thumb-h"));

    for (l = children; l; l = l->next) {
        GtkWidget *img = g_object_get_data(G_OBJECT(l->data), "thumb");
        const Media *m = g_object_get_data(G_OBJECT(l->data), "media");
        if (img && m && m->preview_url && !g_object_get_data(G_OBJECT(img), "loaded")) {
            g_object_set_data(G_OBJECT(img), "loaded", GINT_TO_POINTER(1));
            load_into(img, m->preview_url, w, h);
        }
    }
    g_list_free(children);
}

static void reveal_clicked(GtkButton *b, gpointer data)
{
    GtkWidget *box = data;
    gtk_widget_hide(GTK_WIDGET(b));
    gtk_widget_set_no_show_all(box, FALSE);
    gtk_widget_show_all(box);
    load_thumbs(box);
}

/* "Never" mode: a row of small buttons, no pictures downloaded. */
static GtkWidget *media_buttons(const Status *s)
{
    GtkWidget *box = gtk_hbox_new(FALSE, 4);
    guint i;

    for (i = 0; i < s->media->len; i++) {
        Media *m = media_copy(g_ptr_array_index(s->media, i));
        GtkWidget *b = gtk_button_new_with_label(media_badge(m->type));
        gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_HALF);
        gtk_widget_set_tooltip_text(b, m->description && *m->description
                                       ? m->description : _("No description"));
        g_object_set_data_full(G_OBJECT(b), "media", m, media_free);
        g_signal_connect(b, "clicked", G_CALLBACK(media_button_clicked), m);
        gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
    }
    return box;
}

static GtkWidget *media_box(const Status *s, int text_width, GtkWidget **reveal)
{
    guint i, n = MIN(s->media->len, 4);
    int room = label_width(text_width);
    /* Up to 4 pictures in a 2x2 grid, never wider than the text. */
    GtkWidget *box = gtk_table_new(n > 2 ? 2 : 1, n > 1 ? 2 : 1, FALSE);
    int tw = n == 1 ? MIN(THUMB_ONE_W, room - 10) : MIN(THUMB_MANY_W, (room - 20) / 2);
    int th = n == 1 ? tw * THUMB_ONE_H / THUMB_ONE_W : tw * THUMB_MANY_H / THUMB_MANY_W;
    int pw = tw / 2, ph = th / 2;
    const char *ask = NULL;

    g_object_set_data(G_OBJECT(box), "thumb-w", GINT_TO_POINTER(tw));
    g_object_set_data(G_OBJECT(box), "thumb-h", GINT_TO_POINTER(th));

    *reveal = NULL;
    for (i = 0; i < n; i++) {
        Media *m = media_copy(g_ptr_array_index(s->media, i));
        GtkWidget *ev = gtk_event_box_new();
        GtkWidget *frame = gtk_frame_new(NULL);
        GtkWidget *vb = gtk_vbox_new(FALSE, 0);
        GtkWidget *img = gtk_image_new_from_stock(GTK_STOCK_MISSING_IMAGE,
                                                  GTK_ICON_SIZE_DIALOG);

        /* The event box has no window of its own: the card shows through. */
        gtk_event_box_set_visible_window(GTK_EVENT_BOX(ev), FALSE);
        gtk_widget_set_size_request(img, pw, ph);
        gtk_box_pack_start(GTK_BOX(vb), img, FALSE, FALSE, 0);
        if (strcmp(m->type, "image") != 0) {
            GtkWidget *bl = gtk_label_new(NULL);
            char *mk = g_markup_printf_escaped("<small>%s</small>", media_badge(m->type));
            gtk_label_set_markup(GTK_LABEL(bl), mk);
            g_free(mk);
            gtk_box_pack_start(GTK_BOX(vb), bl, FALSE, FALSE, 2);
        }
        gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_ETCHED_IN);
        gtk_container_add(GTK_CONTAINER(frame), vb);
        gtk_container_add(GTK_CONTAINER(ev), frame);
        gtk_widget_set_tooltip_text(ev, m->description && *m->description
                                        ? m->description : _("No description"));

        g_object_set_data(G_OBJECT(ev), "thumb", img);
        g_object_set_data_full(G_OBJECT(ev), "media", m, media_free);
        g_signal_connect(ev, "button-press-event", G_CALLBACK(media_clicked), m);
        gtk_table_attach(GTK_TABLE(box), ev, i % 2, i % 2 + 1, i / 2, i / 2 + 1,
                         GTK_FILL, GTK_FILL, 2, 2);
    }

    if (s->sensitive && !config.show_sensitive)
        ask = _("Sensitive media: click to show");
    else if (config.thumbnails == THUMBS_CLICK)
        ask = n == 1 ? _("Show the attachment") : _("Show the attachments");

    if (ask) {
        GtkWidget *b = gtk_button_new_with_label(ask);
        gtk_widget_set_no_show_all(box, TRUE);
        g_signal_connect(b, "clicked", G_CALLBACK(reveal_clicked), box);
        *reveal = b;
    } else {
        load_thumbs(box);
    }
    return box;
}

/* ---------------------------------------------------------------- card */

static gboolean card_expose(GtkWidget *w, GdkEventExpose *ev, gpointer data)
{
    GtkStyle *st = gtk_widget_get_style(w);
    GdkColor *fill = &st->base[GTK_STATE_NORMAL];
    double lum = (0.3 * fill->red + 0.59 * fill->green + 0.11 * fill->blue) / 65535.0;
    double k = lum > 0.5 ? 0.86 : 1.25;   /* border a bit darker / lighter */
    GtkAllocation a;
    cairo_t *cr;

    (void)data;
    gtk_widget_get_allocation(w, &a);
    cr = gdk_cairo_create(gtk_widget_get_window(w));
    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);
    rounded_rect(cr, a.x + 0.5, a.y + 0.5, a.width - 1, a.height - 1, CARD_RADIUS);
    gdk_cairo_set_source_color(cr, fill);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, MIN(1.0, fill->red / 65535.0 * k),
                         MIN(1.0, fill->green / 65535.0 * k),
                         MIN(1.0, fill->blue / 65535.0 * k));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    cairo_destroy(cr);
    return FALSE;   /* now GTK draws the contents on top */
}

/* Puts content on a card (styled) or returns a classic post. The returned
 * widget is the one the timeline keeps. */
static GtkWidget *wrap(GtkWidget *content)
{
    GtkWidget *outer, *card;

    if (view_get() == VIEW_CLASSIC) {
        outer = gtk_vbox_new(FALSE, 0);
        gtk_container_set_border_width(GTK_CONTAINER(content), 6);
        gtk_box_pack_start(GTK_BOX(outer), content, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(outer), gtk_hseparator_new(), FALSE, FALSE, 0);
        return outer;
    }
    card = gtk_alignment_new(0, 0, 1, 1);
    gtk_alignment_set_padding(GTK_ALIGNMENT(card), CARD_PAD, CARD_PAD, CARD_PAD, CARD_PAD);
    gtk_container_add(GTK_CONTAINER(card), content);
    g_signal_connect(card, "expose-event", G_CALLBACK(card_expose), NULL);
    /* GtkAlignment normally draws nothing, so GTK does not repaint it when
     * its size changes (e.g. when a picture arrives); the card needs it. */
    gtk_widget_set_redraw_on_allocate(card, TRUE);
    outer = gtk_alignment_new(0, 0, 1, 1);
    gtk_alignment_set_padding(GTK_ALIGNMENT(outer), CARD_MARGIN, CARD_MARGIN,
                              CARD_MARGIN + 1, CARD_MARGIN + 1);
    gtk_container_add(GTK_CONTAINER(outer), card);
    return outer;
}

/* --------------------------------------------------------------- post */

static void cw_toggled(GtkToggleButton *b, gpointer data)
{
    GtkWidget *body = data;
    if (gtk_toggle_button_get_active(b)) {
        gtk_button_set_label(GTK_BUTTON(b), _("Show less"));
        gtk_widget_set_no_show_all(body, FALSE);
        gtk_widget_show_all(body);
        /* Hidden media inside keep their own "show" button. */
    } else {
        gtk_button_set_label(GTK_BUTTON(b), _("Show more"));
        gtk_widget_hide(body);
    }
}

/* Text of the small line above a notification: "★ Ana favorited your
 * post", "+ Ana followed you"... */
static char *top_line(const Status *st)
{
    const char *who = st->display_name && *st->display_name ? st->display_name
                                                              : (st->acct ? st->acct : "");
    const char *t = st->notif_type;

    if (!t)
        return NULL;
    if (strcmp(t, "mention") == 0)
        return g_strdup_printf(_("@ %s mentioned you"), who);
    if (strcmp(t, "reblog") == 0)
        return g_strdup_printf(_("\xe2\x86\xbb %s boosted your post"), who);
    if (strcmp(t, "favourite") == 0)
        return g_strdup_printf(_("\xe2\x98\x85 %s favorited your post"), who);
    if (strcmp(t, "follow") == 0)
        return g_strdup_printf(_("+ %s followed you"), who);
    if (strcmp(t, "follow_request") == 0)
        return g_strdup_printf(_("+ %s wants to follow you"), who);
    if (strcmp(t, "poll") == 0)
        return g_strdup(_("\xe2\x98\xb0 A poll has ended"));
    if (strcmp(t, "status") == 0)
        return g_strdup_printf(_("%s posted"), who);
    if (strcmp(t, "update") == 0)
        return g_strdup_printf(_("\xe2\x9c\x8e %s edited a post"), who);
    if (strcmp(t, "quote") == 0)
        return g_strdup_printf(_("\xe2\x80\x9c %s quoted your post"), who);
    if (strcmp(t, "admin.sign_up") == 0)
        return g_strdup_printf(_("%s signed up"), who);
    if (strcmp(t, "admin.report") == 0)
        return g_strdup_printf(_("%s sent a report"), who);
    return g_strdup_printf("%s: %s", who, t);
}

static GtkWidget *small_grey_label(const char *text, int pad)
{
    GtkWidget *w = gtk_label_new(NULL);
    char *m = g_markup_printf_escaped("<small><span foreground=\"%s\">%s</span></small>",
                                      theme_secondary(), text);
    char *em = emoji_markup(m);
    gtk_label_set_markup(GTK_LABEL(w), em);
    g_free(em);
    gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_END);
    gtk_misc_set_alignment(GTK_MISC(w), 0, 0.5);
    gtk_misc_set_padding(GTK_MISC(w), pad, 0);
    g_free(m);
    return w;
}

static const char *best_name(const Status *s)
{
    return s->display_name && *s->display_name ? s->display_name
                                               : (s->acct ? s->acct : "");
}

/* A notification without a post (follow, sign-up...): avatar and name. */
static GtkWidget *account_row(GtkWidget *post, const Status *st, int text_width)
{
    GtkWidget *hbox = gtk_hbox_new(FALSE, 8);
    GtkWidget *avatar = gtk_image_new();
    GtkWidget *w;
    char *markup, *when, *full;

    gtk_widget_set_size_request(avatar, POST_AVATAR_SIZE, POST_AVATAR_SIZE);
    gtk_box_pack_start(GTK_BOX(hbox), avatar, FALSE, FALSE, 0);
    load_avatar(avatar, st->avatar);
    when = relative_time(st->created_at, &full);
    if (st->url && *st->url)
        markup = g_markup_printf_escaped(
            "<b>%s</b>\n<span foreground=\"%s\">@%s \xc2\xb7 %s</span>  "
            "<small><a href=\"%s\">%s</a></small>",
            best_name(st), theme_secondary(), st->acct ? st->acct : "", when,
            st->url, _("Profile"));
    else
        markup = g_markup_printf_escaped(
            "<b>%s</b>\n<span foreground=\"%s\">@%s \xc2\xb7 %s</span>",
            best_name(st), theme_secondary(), st->acct ? st->acct : "", when);
    w = wrapped_label(post, markup, text_width);
    gtk_box_pack_start(GTK_BOX(hbox), w, TRUE, TRUE, 0);
    g_free(markup);
    g_free(when);
    g_free(full);
    return hbox;
}

GtkWidget *post_new(const Status *st, int text_width)
{
    const Status *s = st->reblog ? st->reblog : st;
    GtkWidget *content = gtk_vbox_new(FALSE, 4);
    GtkWidget *post = wrap(content);
    GtkWidget *hbox, *avatar, *aalign, *col, *body, *w, *content_label = NULL;
    char *markup, *when, *full, *top = NULL;

    g_object_set_data_full(G_OBJECT(post), "post-id", g_strdup(st->id), g_free);

    /* "↻ X boosted" or what a notification is about */
    if (st->notif_type) {
        top = top_line(st);
    } else if (st->reblog) {
        char *t = g_strdup_printf(_("%s boosted"), best_name(st));
        top = g_strdup_printf("\xe2\x86\xbb %s", t);
        g_free(t);
    }
    if (top) {
        gtk_box_pack_start(GTK_BOX(content),
                           small_grey_label(top, st->reblog ? POST_AVATAR_SIZE + 8 : 0),
                           FALSE, FALSE, 0);
        g_free(top);
    }
    if (st->notif_type && !st->reblog) {
        gtk_box_pack_start(GTK_BOX(content), account_row(post, st, text_width),
                           FALSE, FALSE, 0);
        gtk_widget_show_all(post);
        return post;
    }

    hbox = gtk_hbox_new(FALSE, 8);
    gtk_box_pack_start(GTK_BOX(content), hbox, FALSE, FALSE, 0);

    avatar = gtk_image_new();
    gtk_widget_set_size_request(avatar, POST_AVATAR_SIZE, POST_AVATAR_SIZE);
    aalign = gtk_alignment_new(0.5, 0, 0, 0);
    gtk_container_add(GTK_CONTAINER(aalign), avatar);
    gtk_box_pack_start(GTK_BOX(hbox), aalign, FALSE, FALSE, 0);
    load_avatar(avatar, s->avatar);

    col = gtk_vbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(hbox), col, TRUE, TRUE, 0);

    /* Header: name, @acct and time */
    when = relative_time(s->created_at, &full);
    markup = g_markup_printf_escaped("<b>%s</b>  <span foreground=\"%s\">@%s \xc2\xb7 %s</span>",
                                     best_name(s), theme_secondary(),
                                     s->acct ? s->acct : "", when);
    w = wrapped_label(post, markup, text_width);
    if (full)
        gtk_widget_set_tooltip_text(w, full);
    gtk_box_pack_start(GTK_BOX(col), w, FALSE, FALSE, 0);
    g_free(markup);
    g_free(when);
    g_free(full);

    /* Everything a content warning hides goes into body. */
    body = gtk_vbox_new(FALSE, 4);
    if (s->spoiler && *s->spoiler) {
        GtkWidget *cwbox = gtk_hbox_new(FALSE, 6);
        GtkWidget *btn = gtk_toggle_button_new_with_label(_("Show more"));
        markup = g_markup_printf_escaped("<b>\xe2\x9a\xa0 %s</b>", s->spoiler);
        w = wrapped_label(post, markup, text_width);
        g_free(markup);
        gtk_box_pack_start(GTK_BOX(col), w, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(cwbox), btn, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(col), cwbox, FALSE, FALSE, 0);
        gtk_widget_set_no_show_all(body, TRUE);
        g_signal_connect(btn, "toggled", G_CALLBACK(cw_toggled), body);
        if (config.expand_cw)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), TRUE);
    }
    gtk_box_pack_start(GTK_BOX(col), body, FALSE, FALSE, 0);

    markup = html_to_pango(s->content);
    if (*markup) {
        content_label = wrapped_label(post, markup, text_width);
        /* Kept to come back from a translation. */
        g_object_set_data_full(G_OBJECT(content_label), "original", g_strdup(markup), g_free);
        gtk_box_pack_start(GTK_BOX(body), content_label, FALSE, FALSE, 0);
    }
    g_free(markup);

    if (s->has_poll) {
        w = wrapped_label(post, _("<i>This post has a poll. Open it in the browser to vote.</i>"),
                          text_width);
        gtk_box_pack_start(GTK_BOX(body), w, FALSE, FALSE, 0);
    }

    if (s->media && s->media->len) {
        if (config.thumbnails == THUMBS_NEVER) {
            gtk_box_pack_start(GTK_BOX(body), media_buttons(s), FALSE, FALSE, 0);
        } else {
            GtkWidget *reveal, *al;
            GtkWidget *mb = media_box(s, text_width, &reveal);
            if (reveal) {
                GtkWidget *rb = gtk_hbox_new(FALSE, 0);
                gtk_box_pack_start(GTK_BOX(rb), reveal, FALSE, FALSE, 0);
                gtk_box_pack_start(GTK_BOX(body), rb, FALSE, FALSE, 0);
            }
            /* Keep the grid at its natural size, aligned to the left. */
            al = gtk_alignment_new(0, 0, 0, 0);
            gtk_container_add(GTK_CONTAINER(al), mb);
            gtk_box_pack_start(GTK_BOX(body), al, FALSE, FALSE, 0);
        }
    }

    /* Footer: counters, a link to the post and "Translate" when it makes
     * sense. Everything is in one label: fewer widgets per post. */
    {
        char *counters = g_markup_printf_escaped(
            "<span foreground=\"%s\">\xe2\x86\xa9 %d    \xe2\x86\xbb %d    \xe2\x98\x85 %d</span>",
            theme_secondary(), s->replies, s->reblogs, s->favourites);
        char *base;
        if (s->url && *s->url) {
            char *link = g_markup_printf_escaped("<a href=\"%s\">%s</a>", s->url, _("Open"));
            base = g_strdup_printf("%s    %s", counters, link);
            g_free(link);
        } else {
            base = g_strdup(counters);
        }
        w = wrapped_label(post, "", text_width);
        g_object_set_data_full(G_OBJECT(w), "footer-base", base, g_free);
        if (content_label && can_translate(s)) {
            g_object_set_data(G_OBJECT(w), "content-label", content_label);
            g_object_set_data_full(G_OBJECT(w), "status-id", g_strdup(s->id), g_free);
        }
        set_footer(w, FALSE);
        gtk_box_pack_start(GTK_BOX(col), w, FALSE, FALSE, 0);
        g_free(counters);
    }

    gtk_widget_show_all(post);
    return post;
}

void post_set_width(GtkWidget *post, int text_width)
{
    GSList *l;
    for (l = g_object_get_data(G_OBJECT(post), "labels"); l; l = l->next)
        gtk_widget_set_size_request(GTK_WIDGET(l->data), label_width(text_width), -1);
}

const char *post_get_id(GtkWidget *post)
{
    return g_object_get_data(G_OBJECT(post), "post-id");
}
