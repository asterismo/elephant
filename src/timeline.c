/* Elephant - one column of the deck
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Posts are kept newest first in a GtkVBox. New posts are fetched with
 * min_id (the batch right after the newest one we have), older ones with
 * max_id. Trending posts have no ids to page with: they use offset and a
 * refresh reloads them. At most config.max_posts stay in memory per column.
 *
 * Updates: when the server allows it, a column listens to Mastodon's
 * streaming API and new posts arrive by themselves. Otherwise (or while
 * the stream is down) it refreshes every focus_seconds while the window is
 * in front, every idle_minutes in the background, and at once when the
 * window comes back to the front. New posts that arrive while the user is
 * reading further down wait behind a "N new posts" button, so nothing
 * moves under the reader.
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
#include <math.h>
#include <string.h>

#define PAGE_SIZE       40
#define TRENDS_PAGE     20
#define MAX_CATCHUP     5     /* extra pages fetched in a row on refresh */
#define COLUMN_MIN_W    300
#define TICK_SECONDS    1     /* how often the refresh clock is checked */
#define LIVE_BATCH      40    /* most posts shown from one burst of the stream */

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
    int catchup;
    GHashTable *ids;          /* ids of the posts on screen, to skip repeats */
    gint64 last_refresh;      /* monotonic time of the last refresh, in us */
    /* live updates */
    char *stream_path;        /* e.g. /api/v1/streaming/public, or NULL */
    NetStream *stream;
    gboolean live;            /* the stream is connected */
    GPtrArray *incoming;      /* Status*: posts from the stream not shown yet */
    guint incoming_id;        /* timeout that shows them */
    /* new posts waiting while the user reads further down */
    GPtrArray *pending;       /* GtkWidget*, newest first */
    GtkWidget *new_btn, *title_lbl;
    GtkWidget *bar;           /* the refresh cycle, under the header */
    gint64 busy_since;        /* when the request on the way started */
    gint64 live_flash;        /* when the last live post arrived */
};

static guint anim_id;         /* frames of the bar while something moves */
static void bar_changed(Timeline *t);

static GList *all_timelines;
static gboolean app_focused = TRUE;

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

static void update_new_button(Timeline *t)
{
    if (t->pending->len) {
        char *l = g_strdup_printf(ngettext("\xe2\x86\x91 %u new post", "\xe2\x86\x91 %u new posts",
                                           t->pending->len), t->pending->len);
        gtk_button_set_label(GTK_BUTTON(t->new_btn), l);
        g_free(l);
        gtk_widget_show(t->new_btn);
    } else {
        gtk_widget_hide(t->new_btn);
    }
}

static void drop_pending(Timeline *t)
{
    guint i;
    for (i = 0; i < t->pending->len; i++) {
        GtkWidget *w = g_ptr_array_index(t->pending, i);
        g_hash_table_remove(t->ids, post_get_id(w));
        t->count--;
        gtk_widget_destroy(w);
        g_object_unref(w);
    }
    g_ptr_array_set_size(t->pending, 0);
    update_new_button(t);
}

/* Shows the waiting posts at the top. */
static void flush_pending(Timeline *t)
{
    guint i;

    if (!t->pending->len)
        return;
    for (i = 0; i < t->pending->len; i++) {
        GtkWidget *w = g_ptr_array_index(t->pending, i);
        gtk_box_pack_start(GTK_BOX(t->box), w, FALSE, FALSE, 0);
        gtk_box_reorder_child(GTK_BOX(t->box), w, (int)i);
        g_object_unref(w);
    }
    g_ptr_array_set_size(t->pending, 0);
    update_new_button(t);
    trim(t, FALSE);
}

static void clear(Timeline *t)
{
    GList *l = gtk_container_get_children(GTK_CONTAINER(t->box)), *e;
    for (e = l; e; e = e->next)
        gtk_widget_destroy(GTK_WIDGET(e->data));
    g_list_free(l);
    drop_pending(t);
    g_ptr_array_set_size(t->incoming, 0);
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
static gboolean at_top(Timeline *t);

/* Mastodon ids grow with time: a longer id is newer. */
static gboolean newer_id(const char *a, const char *b)
{
    size_t la, lb;
    if (!a)
        return FALSE;
    if (!b)
        return TRUE;
    la = strlen(a);
    lb = strlen(b);
    return la != lb ? la > lb : strcmp(a, b) > 0;
}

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
    gboolean waiting;

    if (rq->generation != t->generation) {
        g_free(rq);
        return;
    }
    g_free(rq);
    t->busy = FALSE;
    bar_changed(t);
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
        /* The batch comes newest first: insert it in order at the top, or
         * keep it waiting if the user is reading further down. */
        waiting = !at_top(t) || t->pending->len > 0;
        before = t->count;
        for (i = 0; i < arr->len; i++) {
            GtkWidget *w = new_post(t, g_ptr_array_index(arr, i));
            if (!w)
                continue;
            if (waiting) {
                g_ptr_array_insert(t->pending, pos++, g_object_ref_sink(w));
                continue;
            }
            gtk_box_pack_start(GTK_BOX(t->box), w, FALSE, FALSE, 0);
            gtk_box_reorder_child(GTK_BOX(t->box), w, pos++);
        }
        if (waiting)
            update_new_button(t);
        if (arr->len) {
            Status *first = g_ptr_array_index(arr, 0);
            if (newer_id(first->id, t->newest_id))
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
        if (!t->pending->len)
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
    t->busy_since = g_get_monotonic_time();
    bar_changed(t);
    net_request("GET", url->str, t->acc->token, NULL, loaded, rq);
    g_string_free(url, TRUE);
}

void timeline_refresh(Timeline *t)
{
    if (!t->acc || t->busy)
        return;
    t->last_refresh = g_get_monotonic_time();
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

/* ------------------------------------------------------- the cycle bar */

#define LIVE_MIN_CYCLE 60     /* seconds: a live column needs few checks */

/* Microseconds between refreshes of this column now; 0 = never. A live
 * column also refreshes now and then (at most once a minute), to catch
 * anything the stream may have missed. */
static gint64 cycle_of(Timeline *t)
{
    gint64 sec = app_focused ? (gint64)config.focus_seconds : (gint64)config.idle_minutes * 60;
    if (sec > 0 && t->live && sec < LIVE_MIN_CYCLE)
        sec = LIVE_MIN_CYCLE;
    return sec * G_USEC_PER_SEC;
}

/* A thin bar under the header shows the refresh cycle:
 *  - loading: a short segment that slides back and forth;
 *  - waiting for the next refresh: it fills up, and it is full when the
 *    column refreshes (like an hourglass): violet, or green when live;
 *  - live: a post that arrives makes the whole bar light up a moment. */
static gboolean bar_expose(GtkWidget *w, GdkEventExpose *ev, gpointer data)
{
    Timeline *t = data;
    GtkStyle *st = gtk_widget_get_style(w);
    GdkColor *fg = &st->fg[GTK_STATE_NORMAL];
    gint64 now = g_get_monotonic_time();
    GtkAllocation a;
    cairo_t *cr;
    double width;

    (void)ev;
    gtk_widget_get_allocation(w, &a);
    /* a drawing area has its own window: coordinates start at 0, 0 */
    cr = gdk_cairo_create(gtk_widget_get_window(w));
    width = a.width;
    /* the base line, as the separator was */
    cairo_set_source_rgba(cr, fg->red / 65535., fg->green / 65535., fg->blue / 65535., .12);
    cairo_rectangle(cr, 0, a.height - 1, width, 1);
    cairo_fill(cr);

    if (t->acc && t->busy) {
        double ph = fmod((now - t->busy_since) / 900000.0, 2.0);   /* 0.9 s each way */
        double x = (ph < 1 ? ph : 2 - ph) * width * .75;
        cairo_pattern_t *g = cairo_pattern_create_linear(x, 0, x + width * .25, 0);
        cairo_pattern_add_color_stop_rgba(g, 0, .39, .39, 1, 0);
        cairo_pattern_add_color_stop_rgba(g, .5, .39, .39, 1, 1);
        cairo_pattern_add_color_stop_rgba(g, 1, .39, .39, 1, 0);
        cairo_set_source(cr, g);
        cairo_rectangle(cr, x, 0, width * .25, a.height);
        cairo_fill(cr);
        cairo_pattern_destroy(g);
    } else if (t->acc && t->kind != TIMELINE_TRENDS) {
        gint64 due = cycle_of(t);
        double age = (now - t->live_flash) / 1000000.0, glow = age < 1.2 ? 1 - age / 1.2 : 0;
        double r = t->live ? .25 : .39, g = t->live ? .73 : .39, b = t->live ? .31 : 1;
        if (glow > 0) {   /* a live post just arrived */
            cairo_set_source_rgba(cr, r, g, b, .35 * glow);
            cairo_rectangle(cr, 0, 0, width, a.height);
            cairo_fill(cr);
        }
        if (due > 0) {
            double f = CLAMP((double)(now - t->last_refresh) / due, 0, 1);
            cairo_set_source_rgba(cr, r, g, b, .6 + .4 * glow);
            cairo_rectangle(cr, 0, a.height - 2, width * f, 2);
            cairo_fill(cr);
        }
    }
    cairo_destroy(cr);
    return TRUE;
}

/* Redraws the bars: often while something moves, once a second else. */
static gboolean bar_frame(gpointer data)
{
    GList *l;
    gboolean moving = FALSE;
    gint64 now = g_get_monotonic_time();

    (void)data;
    for (l = all_timelines; l; l = l->next) {
        Timeline *t = l->data;
        if (!t->bar || !gtk_widget_get_mapped(t->bar))
            continue;
        if (t->busy || (t->live && now - t->live_flash < 1600000))
            moving = TRUE;
        gtk_widget_queue_draw(t->bar);
    }
    if (!moving) {
        anim_id = 0;
        return FALSE;
    }
    return TRUE;
}

static void bar_changed(Timeline *t)
{
    if (t->bar)
        gtk_widget_queue_draw(t->bar);
    if ((t->busy || t->live) && !anim_id)
        anim_id = g_timeout_add(60, bar_frame, NULL);
}

static gboolean bar_second(gpointer data)
{
    GList *l;
    (void)data;
    for (l = all_timelines; l; l = l->next) {
        Timeline *t = l->data;
        if (t->bar && t->acc && !t->busy && gtk_widget_get_mapped(t->bar))
            gtk_widget_queue_draw(t->bar);
    }
    return TRUE;
}

/* ------------------------------------------------------------ updating */

/* Checked every few seconds: is it time to refresh this column? */
static gboolean tick(gpointer data)
{
    GList *l;
    gint64 now = g_get_monotonic_time();

    (void)data;
    for (l = all_timelines; l; l = l->next) {
        Timeline *t = l->data;
        gint64 due;
        if (!t->acc || t->kind == TIMELINE_TRENDS || t->busy)
            continue;
        due = cycle_of(t);
        if (due > 0 && now - t->last_refresh >= due)
            timeline_refresh(t);
    }
    return TRUE;
}

void timeline_set_app_focus(gboolean focused)
{
    GList *l;
    gint64 now = g_get_monotonic_time();

    if (focused && !app_focused) {
        /* back in front: bring every column up to date at once */
        for (l = all_timelines; l; l = l->next) {
            Timeline *t = l->data;
            if (t->acc && t->kind != TIMELINE_TRENDS && !t->live &&
                now - t->last_refresh > 10 * G_USEC_PER_SEC)
                timeline_refresh(t);
        }
    }
    app_focused = focused;
}

static void set_title(Timeline *t)
{
    char *m = t->live
        ? g_markup_printf_escaped("<b>%s</b> <span foreground=\"#3fb950\">\xe2\x97\x8f</span>", t->title)
        : g_markup_printf_escaped("<b>%s</b>", t->title);
    gtk_label_set_markup(GTK_LABEL(t->title_lbl), m);
    gtk_widget_set_tooltip_text(t->title_lbl, t->live ? _("Live: new posts arrive by themselves")
                                                      : NULL);
    g_free(m);
}

/* Shows the posts that came from the stream, at most once a second, so a
 * busy federated timeline does not keep the machine drawing. */
static gboolean show_incoming(gpointer data)
{
    Timeline *t = data;
    gboolean waiting = !at_top(t) || t->pending->len > 0;
    guint first, i;
    int added = 0;

    t->incoming_id = 0;
    /* incoming is oldest first; from a burst, only the newest are shown */
    first = t->incoming->len > LIVE_BATCH ? t->incoming->len - LIVE_BATCH : 0;
    for (i = first; i < t->incoming->len; i++) {
        Status *s = g_ptr_array_index(t->incoming, i);
        GtkWidget *w = new_post(t, s);
        if (!w)
            continue;
        if (newer_id(s->id, t->newest_id))
            set_id(&t->newest_id, s->id);
        if (!t->oldest_id)
            set_id(&t->oldest_id, s->id);
        if (waiting) {
            g_ptr_array_insert(t->pending, 0, g_object_ref_sink(w));
        } else {
            gtk_box_pack_start(GTK_BOX(t->box), w, FALSE, FALSE, 0);
            gtk_box_reorder_child(GTK_BOX(t->box), w, 0);
        }
        added++;
    }
    g_ptr_array_set_size(t->incoming, 0);
    if (added) {
        t->live_flash = g_get_monotonic_time();
        bar_changed(t);
    }
    if (waiting) {
        /* keep the waiting list within the column's limit */
        while (t->pending->len > (guint)config.max_posts) {
            GtkWidget *w = g_ptr_array_index(t->pending, t->pending->len - 1);
            g_hash_table_remove(t->ids, post_get_id(w));
            t->count--;
            gtk_widget_destroy(w);
            g_object_unref(w);
            g_ptr_array_remove_index(t->pending, t->pending->len - 1);
        }
        update_new_button(t);
    } else if (added) {
        trim(t, FALSE);
    }
    if (t->count > 0)
        gtk_widget_show(t->more_btn);
    return FALSE;
}

static GtkWidget *find_post(Timeline *t, const char *id, guint *pending_index)
{
    GList *l = gtk_container_get_children(GTK_CONTAINER(t->box)), *e;
    GtkWidget *found = NULL;
    guint i;

    for (e = l; e && !found; e = e->next)
        if (g_strcmp0(post_get_id(e->data), id) == 0)
            found = e->data;
    g_list_free(l);
    for (i = 0; !found && i < t->pending->len; i++)
        if (g_strcmp0(post_get_id(g_ptr_array_index(t->pending, i)), id) == 0) {
            found = g_ptr_array_index(t->pending, i);
            if (pending_index)
                *pending_index = i;
        }
    return found;
}

static void stream_event(const char *event, const char *data, gpointer ud)
{
    Timeline *t = ud;
    gboolean notif = t->kind == TIMELINE_NOTIFICATIONS;

    if ((!notif && strcmp(event, "update") == 0) ||
        (notif && strcmp(event, "notification") == 0)) {
        char *json = g_strconcat("[", data, "]", NULL);
        GPtrArray *arr = notif ? api_parse_notifications(json, NULL)
                               : api_parse_statuses(json, NULL);
        guint i;
        g_free(json);
        for (i = 0; arr && i < arr->len; i++) {
            g_ptr_array_add(t->incoming, g_ptr_array_index(arr, i));
            arr->pdata[i] = NULL;     /* now owned by incoming */
        }
        if (arr)
            g_ptr_array_unref(arr);
        if (!t->incoming_id)
            t->incoming_id = g_timeout_add(1000, show_incoming, t);
    } else if (strcmp(event, "delete") == 0 && !notif) {
        guint pi = G_MAXUINT;
        GtkWidget *w = find_post(t, data, &pi);
        if (w) {
            g_hash_table_remove(t->ids, data);
            t->count--;
            if (pi != G_MAXUINT) {
                g_ptr_array_remove_index(t->pending, pi);
                gtk_widget_destroy(w);
                g_object_unref(w);
                update_new_button(t);
            } else {
                gtk_widget_destroy(w);
            }
        }
    } else if (strcmp(event, "status.update") == 0 && !notif) {
        /* an edited post: redraw it in its place */
        Status *s = api_parse_status(data);
        GtkWidget *w = s ? find_post(t, s->id, NULL) : NULL;
        if (w && gtk_widget_get_parent(w) == t->box) {
            GtkWidget *nw = post_new(s, t->text_width);
            GValue pos = G_VALUE_INIT;
            g_value_init(&pos, G_TYPE_INT);
            gtk_container_child_get_property(GTK_CONTAINER(t->box), w, "position", &pos);
            gtk_widget_destroy(w);
            gtk_box_pack_start(GTK_BOX(t->box), nw, FALSE, FALSE, 0);
            gtk_box_reorder_child(GTK_BOX(t->box), nw, g_value_get_int(&pos));
        }
        if (s)
            status_free(s);
    }
}

static void stream_state(gboolean connected, gpointer ud)
{
    Timeline *t = ud;
    t->live = connected;
    set_title(t);
    bar_changed(t);
    if (connected)
        timeline_refresh(t);   /* fill the gap while it was down */
}

static void open_stream(Timeline *t)
{
    char *url;
    if (t->stream || !t->acc || !t->acc->streaming)
        return;
    url = g_strconcat(t->acc->streaming, t->stream_path, NULL);
    t->stream = net_stream_open(url, t->acc->token, stream_event, stream_state, t);
    g_free(url);
}

static void close_stream(Timeline *t)
{
    net_stream_close(t->stream);
    t->stream = NULL;
    t->live = FALSE;
    if (t->incoming_id) {
        g_source_remove(t->incoming_id);
        t->incoming_id = 0;
    }
    g_ptr_array_set_size(t->incoming, 0);
    set_title(t);
}

/* The answer of /api/v2/instance: where the streaming API lives. */
static void instance_loaded(NetResp *r, gpointer data)
{
    char *acct = data;
    char *url = r->error ? NULL : api_streaming_url(r->body);
    Account *a = NULL;
    GList *l;

    for (l = all_timelines; l && !a; l = l->next) {
        Timeline *t = l->data;
        if (t->acc && g_strcmp0(t->acc->acct, acct) == 0)
            a = t->acc;
    }
    if (a && a->streaming_state == 1) {
        a->streaming = url ? url : g_strdup(a->instance);
        a->streaming_state = 2;
        url = NULL;
        for (l = all_timelines; l; l = l->next) {
            Timeline *t = l->data;
            if (t->acc == a && t->stream_path && config.live)
                open_stream(t);
        }
    }
    g_free(url);
    g_free(acct);
}

static void want_stream(Timeline *t)
{
    Account *a = t->acc;
    char *url;

    if (!config.live || !t->stream_path || !a || t->stream)
        return;
    if (a->streaming_state == 2) {
        open_stream(t);
        return;
    }
    if (a->streaming_state == 1)
        return;
    a->streaming_state = 1;
    url = g_strconcat(a->instance, "/api/v2/instance", NULL);
    net_request("GET", url, a->token, NULL, instance_loaded, g_strdup(a->acct));
    g_free(url);
}

static void scrolled(GtkAdjustment *adj, gpointer data)
{
    Timeline *t = data;
    /* back at the top: the waiting posts come in by themselves */
    if (t->pending->len && gtk_adjustment_get_value(adj) <= gtk_adjustment_get_lower(adj) + 1)
        flush_pending(t);
}

static void new_clicked(GtkButton *b, gpointer data)
{
    Timeline *t = data;
    (void)b;
    flush_pending(t);
    timeline_scroll_top(t);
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

    t->title = g_strdup(title);
    t->path = g_strdup(path);
    t->kind = kind;
    t->ids = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    t->incoming = g_ptr_array_new_with_free_func((GDestroyNotify)status_free);
    t->pending = g_ptr_array_new();
    t->text_width = COLUMN_MIN_W - 60;   /* corrected on the first allocation */

    /* Header: title and buttons */
    header = gtk_hbox_new(FALSE, 2);
    gtk_container_set_border_width(GTK_CONTAINER(header), 2);
    label = gtk_label_new(NULL);
    t->title_lbl = label;
    set_title(t);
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
    t->bar = gtk_drawing_area_new();
    gtk_widget_set_size_request(t->bar, -1, 3);
    g_signal_connect(t->bar, "expose-event", G_CALLBACK(bar_expose), t);
    gtk_box_pack_start(GTK_BOX(col), t->bar, FALSE, FALSE, 0);
    t->new_btn = gtk_button_new_with_label("");
    gtk_button_set_focus_on_click(GTK_BUTTON(t->new_btn), FALSE);
    gtk_widget_set_tooltip_text(t->new_btn, _("Show the new posts and go to the top"));
    g_signal_connect(t->new_btn, "clicked", G_CALLBACK(new_clicked), t);
    gtk_widget_set_no_show_all(t->new_btn, TRUE);
    gtk_box_pack_start(GTK_BOX(col), t->new_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(col), t->scroll, TRUE, TRUE, 0);
    g_signal_connect(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(t->scroll)),
                     "value-changed", G_CALLBACK(scrolled), t);
    frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(frame), col);
    gtk_widget_set_size_request(frame, COLUMN_MIN_W, -1);
    t->column = frame;
    if (!all_timelines) {
        g_timeout_add_seconds(TICK_SECONDS, tick, NULL);
        g_timeout_add_seconds(1, bar_second, NULL);
    }
    all_timelines = g_list_append(all_timelines, t);
    return t;
}

void timeline_set_stream(Timeline *t, const char *stream_path)
{
    g_free(t->stream_path);
    t->stream_path = g_strdup(stream_path);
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
    close_stream(t);
    t->acc = a;
    clear(t);
    gtk_widget_hide(t->more_btn);
    reset_more_button(t);
    if (a) {
        timeline_refresh(t);
        if (t->kind != TIMELINE_TRENDS)
            want_stream(t);
    }
}

void timeline_scroll_top(Timeline *t)
{
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(t->scroll));
    gtk_adjustment_set_value(adj, gtk_adjustment_get_lower(adj));
}
