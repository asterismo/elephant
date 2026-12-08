/* Elephant - one post
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * A post is plain GTK2 widgets: an avatar, wrapped GtkLabels with Pango
 * markup (links are clickable through "activate-link") and thumbnails.
 * Pictures are fetched and scaled in worker threads.
 */
#include "common.h"
#include "post.h"
#include "app.h"
#include "html.h"
#include "net.h"
#include "viewer.h"

#include <string.h>

#define THUMB_ONE_W   260
#define THUMB_ONE_H   180
#define THUMB_MANY_W  140
#define THUMB_MANY_H  100
#define GREY          "#808080"

/* ------------------------------------------------------------ helpers */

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

/* Avatars repeat a lot (the same people post many times), so the decoded
 * picture is shared: the table maps url -> pixbuf without owning it and
 * forgets the entry when the last GtkImage drops the pixbuf. */
static GHashTable *avatar_cache;

typedef struct {
    GtkWidget *img;
    char *url;
} AvatarReq;

static void avatar_gone(gpointer url, GObject *where)
{
    (void)where;
    g_hash_table_remove(avatar_cache, url);
}

static void avatar_loaded(GdkPixbuf *pb, gpointer data)
{
    AvatarReq *r = data;

    if (pb) {
        GdkPixbuf *have = g_hash_table_lookup(avatar_cache, r->url);
        if (have) {
            pb = have;   /* another post got it first: share that one */
        } else {
            char *key = g_strdup(r->url);
            g_hash_table_insert(avatar_cache, key, pb);
            g_object_weak_ref(G_OBJECT(pb), avatar_gone, key);
        }
        gtk_image_set_from_pixbuf(GTK_IMAGE(r->img), pb);
    }
    g_object_unref(r->img);
    g_free(r->url);
    g_free(r);
}

static void load_avatar(GtkWidget *img, const char *url)
{
    GdkPixbuf *pb;
    AvatarReq *r;

    if (!avatar_cache)
        avatar_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    if (!url || !*url)
        return;
    pb = g_hash_table_lookup(avatar_cache, url);
    if (pb) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(img), pb);
        return;
    }
    r = g_new0(AvatarReq, 1);
    r->img = g_object_ref(img);
    r->url = g_strdup(url);
    net_image(url, POST_AVATAR_SIZE, POST_AVATAR_SIZE, avatar_loaded, r);
}

static gboolean link_activated(GtkLabel *l, const char *uri, gpointer data)
{
    (void)l;
    (void)data;
    app_open_link(uri);
    return TRUE;
}

static void track_label(GtkWidget *post, GtkWidget *label)
{
    GSList *l = g_object_steal_data(G_OBJECT(post), "labels");
    l = g_slist_prepend(l, label);
    g_object_set_data_full(G_OBJECT(post), "labels", l, (GDestroyNotify)g_slist_free);
}

static GtkWidget *wrapped_label(GtkWidget *post, const char *markup, int width)
{
    GtkWidget *w = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(w), markup);
    gtk_label_set_line_wrap(GTK_LABEL(w), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(w), PANGO_WRAP_WORD_CHAR);
    gtk_misc_set_alignment(GTK_MISC(w), 0, 0);
    gtk_widget_set_size_request(w, width, -1);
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

/* ------------------------------------------------------------- media */

static gboolean media_clicked(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    const Media *m = data;
    (void)w;
    if (ev->button != 1)
        return FALSE;
    if (strcmp(m->type, "image") == 0)
        viewer_show(m->url, m->description);
    else if (strcmp(m->type, "video") == 0 || strcmp(m->type, "gifv") == 0 ||
             strcmp(m->type, "audio") == 0)
        app_play_media(m->url);
    else
        app_open_link(m->url);
    return TRUE;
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
    if (strcmp(type, "image") == 0) return NULL;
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

static GtkWidget *media_box(const Status *s, int text_width, GtkWidget **reveal)
{
    guint i, n = MIN(s->media->len, 4);
    /* Up to 4 pictures in a 2x2 grid, never wider than the text. */
    GtkWidget *box = gtk_table_new(n > 2 ? 2 : 1, n > 1 ? 2 : 1, FALSE);
    int tw = n == 1 ? MIN(THUMB_ONE_W, text_width - 10)
                    : MIN(THUMB_MANY_W, (text_width - 20) / 2);
    int th = n == 1 ? tw * THUMB_ONE_H / THUMB_ONE_W : tw * THUMB_MANY_H / THUMB_MANY_W;
    int pw = tw / 2, ph = th / 2;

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
        const char *badge = media_badge(m->type);
        char *tip;

        gtk_widget_set_size_request(img, pw, ph);
        gtk_box_pack_start(GTK_BOX(vb), img, FALSE, FALSE, 0);
        if (badge) {
            GtkWidget *bl = gtk_label_new(NULL);
            char *mk = g_markup_printf_escaped("<small>%s</small>", badge);
            gtk_label_set_markup(GTK_LABEL(bl), mk);
            g_free(mk);
            gtk_box_pack_start(GTK_BOX(vb), bl, FALSE, FALSE, 2);
        }
        gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_ETCHED_IN);
        gtk_container_add(GTK_CONTAINER(frame), vb);
        gtk_container_add(GTK_CONTAINER(ev), frame);

        tip = m->description && *m->description ? g_strdup(m->description)
                                                : g_strdup(_("No description"));
        gtk_widget_set_tooltip_text(ev, tip);
        g_free(tip);

        g_object_set_data(G_OBJECT(ev), "thumb", img);
        g_object_set_data_full(G_OBJECT(ev), "media", m, media_free);
        g_signal_connect(ev, "button-press-event", G_CALLBACK(media_clicked), m);
        gtk_table_attach(GTK_TABLE(box), ev, i % 2, i % 2 + 1, i / 2, i / 2 + 1,
                         GTK_FILL, GTK_FILL, 2, 2);
    }

    if (s->sensitive) {
        GtkWidget *b = gtk_button_new_with_label(_("Sensitive media: click to show"));
        gtk_widget_set_no_show_all(box, TRUE);
        g_signal_connect(b, "clicked", G_CALLBACK(reveal_clicked), box);
        *reveal = b;
    } else {
        load_thumbs(box);
    }
    return box;
}

/* --------------------------------------------------------------- post */

static void cw_toggled(GtkToggleButton *b, gpointer data)
{
    GtkWidget *body = data;
    if (gtk_toggle_button_get_active(b)) {
        gtk_button_set_label(GTK_BUTTON(b), _("Show less"));
        gtk_widget_set_no_show_all(body, FALSE);
        gtk_widget_show_all(body);
        /* Thumbnails of a hidden, sensitive box stay hidden until asked. */
    } else {
        gtk_button_set_label(GTK_BUTTON(b), _("Show more"));
        gtk_widget_hide(body);
    }
}

/* Text of the small line above a post: "↻ Ana boosted",
 * "★ Ana favorited your post"... */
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
    char *m = g_markup_printf_escaped(
        "<small><span foreground=\"" GREY "\">%s</span></small>", text);
    gtk_label_set_markup(GTK_LABEL(w), m);
    gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_END);
    gtk_misc_set_alignment(GTK_MISC(w), 0, 0.5);
    gtk_misc_set_padding(GTK_MISC(w), pad, 0);
    g_free(m);
    return w;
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
            "<b>%s</b>\n<span foreground=\"" GREY "\">@%s \xc2\xb7 %s</span>  "
            "<small><a href=\"%s\">%s</a></small>",
            st->display_name && *st->display_name ? st->display_name : st->acct,
            st->acct ? st->acct : "", when, st->url, _("Profile"));
    else
        markup = g_markup_printf_escaped(
            "<b>%s</b>\n<span foreground=\"" GREY "\">@%s \xc2\xb7 %s</span>",
            st->display_name && *st->display_name ? st->display_name : st->acct,
            st->acct ? st->acct : "", when);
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
    GtkWidget *post = gtk_vbox_new(FALSE, 4);
    GtkWidget *hbox, *avatar, *aalign, *col, *body, *w;
    char *markup, *when, *full, *top;

    gtk_container_set_border_width(GTK_CONTAINER(post), 6);
    g_object_set_data_full(G_OBJECT(post), "post-id", g_strdup(st->id), g_free);

    /* "↻ X boosted" or what a notification is about */
    if (st->notif_type) {
        top = top_line(st);
    } else if (st->reblog) {
        const char *who = st->display_name && *st->display_name ? st->display_name
                                                                 : (st->acct ? st->acct : "");
        char *t = g_strdup_printf(_("%s boosted"), who);
        top = g_strdup_printf("\xe2\x86\xbb %s", t);
        g_free(t);
    } else {
        top = NULL;
    }
    if (top) {
        gtk_box_pack_start(GTK_BOX(post),
                           small_grey_label(top, st->reblog ? POST_AVATAR_SIZE + 8 : 0),
                           FALSE, FALSE, 0);
        g_free(top);
    }
    if (st->notif_type && !st->reblog) {
        gtk_box_pack_start(GTK_BOX(post), account_row(post, st, text_width), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(post), gtk_hseparator_new(), FALSE, FALSE, 2);
        gtk_widget_show_all(post);
        return post;
    }

    hbox = gtk_hbox_new(FALSE, 8);
    gtk_box_pack_start(GTK_BOX(post), hbox, FALSE, FALSE, 0);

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
    markup = g_markup_printf_escaped(
        "<b>%s</b>  <span foreground=\"" GREY "\">@%s \xc2\xb7 %s</span>",
        s->display_name && *s->display_name ? s->display_name : (s->acct ? s->acct : ""),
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
    }
    gtk_box_pack_start(GTK_BOX(col), body, FALSE, FALSE, 0);

    markup = html_to_pango(s->content);
    if (*markup) {
        w = wrapped_label(post, markup, text_width);
        gtk_box_pack_start(GTK_BOX(body), w, FALSE, FALSE, 0);
    }
    g_free(markup);

    if (s->has_poll) {
        w = wrapped_label(post, _("<i>This post has a poll. Open it in the browser to vote.</i>"),
                          text_width);
        gtk_box_pack_start(GTK_BOX(body), w, FALSE, FALSE, 0);
    }

    if (s->media && s->media->len) {
        GtkWidget *reveal;
        GtkWidget *mb = media_box(s, text_width, &reveal);
        if (reveal) {
            GtkWidget *rb = gtk_hbox_new(FALSE, 0);
            gtk_box_pack_start(GTK_BOX(rb), reveal, FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(body), rb, FALSE, FALSE, 0);
        }
        {
            /* Keep the grid at its natural size, aligned to the left. */
            GtkWidget *al = gtk_alignment_new(0, 0, 0, 0);
            gtk_container_add(GTK_CONTAINER(al), mb);
            gtk_box_pack_start(GTK_BOX(body), al, FALSE, FALSE, 0);
        }
    }

    /* Footer: counters and a link to the post */
    if (s->url && *s->url)
        markup = g_markup_printf_escaped(
            "<small><span foreground=\"" GREY "\">\xe2\x86\xa9 %d    \xe2\x86\xbb %d    "
            "\xe2\x98\x85 %d</span>    <a href=\"%s\">%s</a></small>",
            s->replies, s->reblogs, s->favourites, s->url, _("Open"));
    else
        markup = g_markup_printf_escaped(
            "<small><span foreground=\"" GREY "\">\xe2\x86\xa9 %d    \xe2\x86\xbb %d    "
            "\xe2\x98\x85 %d</span></small>",
            s->replies, s->reblogs, s->favourites);
    w = wrapped_label(post, markup, text_width);
    gtk_box_pack_start(GTK_BOX(col), w, FALSE, FALSE, 0);
    g_free(markup);

    gtk_box_pack_start(GTK_BOX(post), gtk_hseparator_new(), FALSE, FALSE, 2);
    gtk_widget_show_all(post);
    return post;
}

void post_set_width(GtkWidget *post, int text_width)
{
    GSList *l;
    for (l = g_object_get_data(G_OBJECT(post), "labels"); l; l = l->next)
        gtk_widget_set_size_request(GTK_WIDGET(l->data), text_width, -1);
}

const char *post_get_id(GtkWidget *post)
{
    return g_object_get_data(G_OBJECT(post), "post-id");
}
