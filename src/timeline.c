/* Elephant - one column of the deck
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Posts are kept newest first in a GtkVBox. New posts are fetched with
 * min_id (the batch right after the newest one we have), older ones with
 * max_id. Trending posts have no ids to page with: they use offset and a
 * refresh reloads them. At most config.max_posts stay in memory per column.
 */
#include "common.h"
#include "timeline.h"
#include "api.h"
#include "app.h"
#include "config.h"
#include "net.h"
#include "post.h"
#include "theme.h"

#include <stdlib.h>
#include <string.h>

#define PAGE_SIZE       40
#define TRENDS_PAGE     20
#define MAX_CATCHUP     5     /* extra pages fetched in a row on refresh */
#define COLUMN_MIN_W    300

struct _Timeline {
    char *title, *path;
    TimelineKind kind;
    GtkWidget *column;        /* header + list */
    GtkWidget *scroll, *box, *more_btn;
    Account *acc;
    char *newest_id, *oldest_id;
    int count;
    int text_width;
    gboolean busy;
    guint generation;         /* answers from an older account are ignored */
    guint timer;
    int catchup;
    GHashTable *ids;          /* ids of the posts on screen, to skip repeats */
};

typedef struct {
    Timeline *t;
    guint generation;
    gboolean older;
    gboolean had_newest;      /* a refresh that may have more new posts waiting */
} Req;

/* ---------------------------------------------------------------- list */

static GtkWidget *nth_post(Timeline *t, int n)
{
    GList *l = gtk_container_get_children(GTK_CONTAINER(t->box));
    GtkWidget *w = NULL;

    if (l) {
        GList *e = n >= 0 ? g_list_nth(l, (guint)n) : g_list_last(l);
        w = e ? e->data : NULL;
    }
    g_list_free(l);
    return w;
}

static void set_id(char **slot, const char *id)
{
    g_free(*slot);
    *slot = g_strdup(id);
}

/* Drops posts beyond max_posts from the bottom (after a refresh) or from
 * the top (after loading older posts). */
static void trim(Timeline *t, gboolean from_top)
{
    gboolean trimmed = FALSE;

    while (t->count > config.max_posts) {
        GtkWidget *w = nth_post(t, from_top ? 0 : -1);
        if (!w)
            break;
        g_hash_table_remove(t->ids, post_get_id(w));
        gtk_widget_destroy(w);
        t->count--;
        trimmed = TRUE;
    }
    if (trimmed) {
        GtkWidget *edge = nth_post(t, from_top ? 0 : -1);
        if (edge)
            set_id(from_top ? &t->newest_id : &t->oldest_id, post_get_id(edge));
        gtk_widget_set_sensitive(t->more_btn, TRUE);
        elephant_trim_memory();
    }
}

static void clear(Timeline *t)
{
    GList *l = gtk_container_get_children(GTK_CONTAINER(t->box)), *e;
    for (e = l; e; e = e->next)
        gtk_widget_destroy(GTK_WIDGET(e->data));
    g_list_free(l);
    g_hash_table_remove_all(t->ids);
    t->count = 0;
    set_id(&t->newest_id, NULL);
    set_id(&t->oldest_id, NULL);
    elephant_trim_memory();
}

static void reset_more_button(Timeline *t)
{
    gtk_button_set_label(GTK_BUTTON(t->more_btn), _("Load older posts"));
    gtk_widget_set_sensitive(t->more_btn, TRUE);
}

/* Creates the widget of a post, or returns NULL if it is already shown
 * (a server may send the same post twice, e.g. in trends or on a retry). */
static GtkWidget *new_post(Timeline *t, const Status *s)
{
    if (!s->id || g_hash_table_lookup(t->ids, s->id))
        return NULL;
    g_hash_table_insert(t->ids, g_strdup(s->id), GINT_TO_POINTER(1));
    t->count++;
    return post_new(s, t->text_width);
}

static void append_posts(Timeline *t, GPtrArray *arr)
{
    guint i;
    for (i = 0; i < arr->len; i++) {
        GtkWidget *w = new_post(t, g_ptr_array_index(arr, i));
        if (w)
            gtk_box_pack_start(GTK_BOX(t->box), w, FALSE, FALSE, 0);
    }
}

/* -------------------------------------------------------------- loading */

static void start_request(Timeline *t, gboolean older);

static void loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    Timeline *t = rq->t;
    gboolean older = rq->older;
    gboolean had_newest = rq->had_newest;
    GPtrArray *arr;
    char *err = NULL;
    guint i;
    int pos = 0, before;

    if (rq->generation != t->generation) {
        g_free(rq);
        return;
    }
    g_free(rq);
    t->busy = FALSE;
    reset_more_button(t);

    if (r->error) {
        char *m = api_error_message(r);
        if (r->status == 401)
            app_status(_("%s: the server rejected the login (%s). Log in again."),
                       t->title, m);
        else
            app_status(_("%s: could not load (%s)"), t->title, m);
        g_free(m);
        t->catchup = 0;
        return;
    }
    arr = t->kind == TIMELINE_NOTIFICATIONS ? api_parse_notifications(r->body, &err)
                                            : api_parse_statuses(r->body, &err);
    if (!arr) {
        app_status("%s: %s", t->title, err);
        g_free(err);
        t->catchup = 0;
        return;
    }

    if (t->kind == TIMELINE_TRENDS) {
        if (!older)
            clear(t);
        append_posts(t, arr);
        if (t->count > 0)
            gtk_widget_show(t->more_btn);
        if (older && arr->len == 0) {
            gtk_button_set_label(GTK_BUTTON(t->more_btn), _("There are no more posts"));
            gtk_widget_set_sensitive(t->more_btn, FALSE);
        }
        app_status(_("%s: updated"), t->title);
    } else if (older) {
        append_posts(t, arr);
        if (arr->len) {
            Status *last = g_ptr_array_index(arr, arr->len - 1);
            set_id(&t->oldest_id, last->id);
            trim(t, TRUE);
            app_status(_("%s: %u older posts loaded"), t->title, arr->len);
        } else {
            gtk_button_set_label(GTK_BUTTON(t->more_btn), _("There are no older posts"));
            gtk_widget_set_sensitive(t->more_btn, FALSE);
        }
    } else {
        /* The batch comes newest first: insert it in order at the top. */
        before = t->count;
        for (i = 0; i < arr->len; i++) {
            GtkWidget *w = new_post(t, g_ptr_array_index(arr, i));
            if (!w)
                continue;
            gtk_box_pack_start(GTK_BOX(t->box), w, FALSE, FALSE, 0);
            gtk_box_reorder_child(GTK_BOX(t->box), w, pos++);
        }
        if (arr->len) {
            Status *first = g_ptr_array_index(arr, 0);
            set_id(&t->newest_id, first->id);
            if (!t->oldest_id) {
                Status *last = g_ptr_array_index(arr, arr->len - 1);
                set_id(&t->oldest_id, last->id);
            }
        }
        if (t->count > 0)
            gtk_widget_show(t->more_btn);

        /* Keep going only while every post of a full page was new. */
        if (had_newest && arr->len == PAGE_SIZE && t->count - before == PAGE_SIZE &&
            t->catchup < MAX_CATCHUP &&
            t->count < config.max_posts) {
            /* More new posts are waiting: fetch the next batch right away. */
            t->catchup++;
            g_ptr_array_unref(arr);
            start_request(t, FALSE);
            return;
        }
        trim(t, FALSE);
        if (arr->len == 0 && t->catchup == 0)
            app_status(_("%s: nothing new"), t->title);
        else
            app_status(_("%s: updated"), t->title);
        t->catchup = 0;
    }
    g_ptr_array_unref(arr);
}

static void start_request(Timeline *t, gboolean older)
{
    Req *rq;
    GString *url;
    char sep;

    if (!t->acc)
        return;
    sep = strchr(t->path, '?') ? '&' : '?';
    url = g_string_new(t->acc->instance);
    if (t->kind == TIMELINE_TRENDS) {
        g_string_append_printf(url, "%s%climit=%d&offset=%d", t->path, sep,
                               TRENDS_PAGE, older ? t->count : 0);
    } else {
        g_string_append_printf(url, "%s%climit=%d", t->path, sep, PAGE_SIZE);
        if (older && t->oldest_id)
            g_string_append_printf(url, "&max_id=%s", t->oldest_id);
        else if (!older && t->newest_id)
            g_string_append_printf(url, "&min_id=%s", t->newest_id);
    }

    rq = g_new0(Req, 1);
    rq->t = t;
    rq->generation = t->generation;
    rq->older = older;
    rq->had_newest = !older && t->newest_id != NULL;
    t->busy = TRUE;
    net_request("GET", url->str, t->acc->token, NULL, loaded, rq);
    g_string_free(url, TRUE);
}

void timeline_refresh(Timeline *t)
{
    if (!t->acc || t->busy)
        return;
    t->catchup = 0;
    start_request(t, FALSE);
}

void timeline_load_more(Timeline *t)
{
    if (!t->acc || t->busy || (t->kind != TIMELINE_TRENDS && !t->oldest_id))
        return;
    gtk_button_set_label(GTK_BUTTON(t->more_btn), _("Loading…"));
    gtk_widget_set_sensitive(t->more_btn, FALSE);
    start_request(t, TRUE);
}

static gboolean at_top(Timeline *t)
{
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(t->scroll));
    return gtk_adjustment_get_value(adj) <= gtk_adjustment_get_lower(adj) + 1;
}

static gboolean auto_refresh(gpointer data)
{
    Timeline *t = data;
    /* Only when the user is at the top: new posts would push down what
     * they are reading. */
    if (at_top(t))
        timeline_refresh(t);
    return TRUE;
}

/* --------------------------------------------------------------- layout */

static void scroll_allocated(GtkWidget *w, GtkAllocation *a, gpointer data)
{
    Timeline *t = data;
    /* avatar + spacing + post borders + scrollbar and margins */
    int width = a->width - POST_AVATAR_SIZE - 8 - 12 - 28;
    GList *l, *e;

    (void)w;
    if (width < 150)
        width = 150;
    if (abs(width - t->text_width) <= 1)
        return;
    t->text_width = width;
    l = gtk_container_get_children(GTK_CONTAINER(t->box));
    for (e = l; e; e = e->next)
        post_set_width(GTK_WIDGET(e->data), width);
    g_list_free(l);
}

static void more_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    timeline_load_more(data);
}

static void refresh_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    timeline_refresh(data);
}

static void top_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    timeline_scroll_top(data);
}

static GtkWidget *header_button(const char *icon, const char *stock, const char *tip,
                                GCallback cb, gpointer data)
{
    GtkWidget *b = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    gtk_container_add(GTK_CONTAINER(b), theme_action_image(icon, stock, GTK_ICON_SIZE_MENU));
    gtk_widget_set_tooltip_text(b, tip);
    g_signal_connect(b, "clicked", cb, data);
    return b;
}

Timeline *timeline_new(const char *title, const char *path, TimelineKind kind)
{
    Timeline *t = g_new0(Timeline, 1);
    GtkWidget *vbox, *header, *label, *align, *frame, *col;
    char *m;

    t->title = g_strdup(title);
    t->path = g_strdup(path);
    t->kind = kind;
    t->ids = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    t->text_width = COLUMN_MIN_W - 60;   /* corrected on the first allocation */

    /* Header: title and buttons */
    header = gtk_hbox_new(FALSE, 2);
    gtk_container_set_border_width(GTK_CONTAINER(header), 2);
    label = gtk_label_new(NULL);
    m = g_markup_printf_escaped("<b>%s</b>", title);
    gtk_label_set_markup(GTK_LABEL(label), m);
    g_free(m);
    gtk_misc_set_alignment(GTK_MISC(label), 0, 0.5);
    gtk_misc_set_padding(GTK_MISC(label), 4, 0);
    gtk_box_pack_start(GTK_BOX(header), label, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(header),
                     header_button("elephant-refresh", GTK_STOCK_REFRESH, _("Refresh this column"),
                                   G_CALLBACK(refresh_clicked), t), FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(header),
                     header_button("elephant-go-top", GTK_STOCK_GOTO_TOP, _("Go to the top"),
                                   G_CALLBACK(top_clicked), t), FALSE, FALSE, 0);

    /* The list */
    t->scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(t->scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_ALWAYS);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(t->scroll), GTK_SHADOW_NONE);
    vbox = gtk_vbox_new(FALSE, 0);
    t->box = gtk_vbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), t->box, FALSE, FALSE, 0);
    t->more_btn = gtk_button_new_with_label("");
    reset_more_button(t);
    g_signal_connect(t->more_btn, "clicked", G_CALLBACK(more_clicked), t);
    align = gtk_alignment_new(0.5, 0, 0, 0);
    gtk_alignment_set_padding(GTK_ALIGNMENT(align), 8, 16, 0, 0);
    gtk_container_add(GTK_CONTAINER(align), t->more_btn);
    gtk_box_pack_start(GTK_BOX(vbox), align, FALSE, FALSE, 0);
    gtk_widget_set_no_show_all(t->more_btn, TRUE);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(t->scroll), vbox);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(t->scroll))),
                                 GTK_SHADOW_NONE);
    g_signal_connect(t->scroll, "size-allocate", G_CALLBACK(scroll_allocated), t);

    col = gtk_vbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(col), header, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(col), gtk_hseparator_new(), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(col), t->scroll, TRUE, TRUE, 0);
    frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(frame), col);
    gtk_widget_set_size_request(frame, COLUMN_MIN_W, -1);
    t->column = frame;
    return t;
}

GtkWidget *timeline_widget(Timeline *t)
{
    return t->column;
}

void timeline_set_account(Timeline *t, Account *a)
{
    t->generation++;
    t->busy = FALSE;
    t->catchup = 0;
    t->acc = a;
    clear(t);
    gtk_widget_hide(t->more_btn);
    reset_more_button(t);
    if (t->timer) {
        g_source_remove(t->timer);
        t->timer = 0;
    }
    if (a) {
        timeline_refresh(t);
        {
        /* Notifications have their own interval. Trends change slowly and
         * reloading them resets the column, so they are refreshed by hand. */
        int minutes = t->kind == TIMELINE_NOTIFICATIONS ? config.notif_minutes
                    : t->kind == TIMELINE_TRENDS ? 0 : config.refresh_minutes;
        if (minutes > 0)
            t->timer = g_timeout_add_seconds((guint)minutes * 60, auto_refresh, t);
        }
    }
}

void timeline_scroll_top(Timeline *t)
{
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(t->scroll));
    gtk_adjustment_set_value(adj, gtk_adjustment_get_lower(adj));
}
