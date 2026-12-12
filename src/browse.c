/* Elephant - browse inside the app: profiles, threads, lists of accounts
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * One window, reused, with a history and a Back button, like a small
 * browser that only knows three kinds of page. Everything comes from the
 * REST API of our own server:
 *   people   GET <path>?limit=80 (favourited_by, reblogged_by, followers...)
 *   profile  GET /api/v1/accounts/:id, /relationships, /:id/statuses
 *   thread   GET /api/v1/statuses/:id and /:id/context
 * A link to another server is first looked up with
 * GET /api/v2/search?q=<url>&resolve=true; if our server cannot find it,
 * it opens in the browser.
 */
#include "common.h"
#include "browse.h"
#include "api.h"
#include "app.h"
#include "compose.h"
#include "emoji.h"
#include "html.h"
#include "net.h"
#include "post.h"
#include "theme.h"

#include <gdk/gdkkeysyms.h>
#include <stdlib.h>
#include <string.h>

#define PROFILE_AVATAR 72
#define PEOPLE_AVATAR  40
#define PAGE_POSTS     20
#define MAX_DEPTH      5

typedef enum { PAGE_PEOPLE, PAGE_PROFILE, PAGE_THREAD, PAGE_RESOLVE, PAGE_TAG } PageKind;

typedef struct {
    PageKind kind;
    char *arg;      /* API path, account id, status id or URL */
    char *title;
} Page;

static struct {
    GtkWidget *window, *back, *title, *web, *scroll, *box, *more;
    GPtrArray *history;          /* Page*, the last one is on screen */
    guint gen;                   /* answers for an older page are ignored */
    int width;                   /* text width for posts */
    char *web_url;               /* the current page in the browser */
    char *oldest;                /* profile: id of the oldest post shown */
    char *account_id;            /* profile: whose */
    GtkWidget *follow_btn, *follows_you, *tag_info;
    char *acct;                  /* profile: @user@server */
    char *tag;                   /* hashtag page: the tag */
    char *posts_base;            /* API path of the posts shown, without paging */
    ApiRelationship rel;         /* profile: following, muting...; tag: following */
    GSList *labels;              /* header labels that follow the width */
    GtkWidget *focus_post;       /* thread: the post that was asked for */
} B;

typedef struct {
    guint gen;
    gpointer extra;
} Req;

static void show_page(void);

static Req *req_new(gpointer extra)
{
    Req *r = g_new0(Req, 1);
    r->gen = B.gen;
    r->extra = extra;
    return r;
}

/* TRUE if the answer is still for the page on screen. */
static gboolean req_current(Req *r)
{
    return B.window && r->gen == B.gen;
}

static void page_free(gpointer p)
{
    Page *pg = p;
    g_free(pg->arg);
    g_free(pg->title);
    g_free(pg);
}

static Page *top_page(void)
{
    return B.history && B.history->len ? g_ptr_array_index(B.history, B.history->len - 1) : NULL;
}

static void api_get(const char *path, NetCallback cb, gpointer data)
{
    Account *acc = app_account();
    char *url;
    if (!acc)
        return;
    url = g_strconcat(acc->instance, path, NULL);
    net_request("GET", url, acc->token, NULL, cb, data);
    g_free(url);
}

static void set_web_url(const char *url)
{
    g_free(B.web_url);
    B.web_url = g_strdup(url);
    gtk_widget_set_sensitive(B.web, url && *url);
}

static void set_title(const char *title)
{
    char *m = g_markup_printf_escaped("<b>%s</b>", title ? title : "");
    char *em = emoji_markup(m);
    gtk_label_set_markup(GTK_LABEL(B.title), em);
    gtk_window_set_title(GTK_WINDOW(B.window), title ? title : "Elephant");
    g_free(em);
    g_free(m);
}

static void message(const char *text)
{
    GtkWidget *l = gtk_label_new(text);
    gtk_misc_set_padding(GTK_MISC(l), 8, 16);
    gtk_box_pack_start(GTK_BOX(B.box), l, FALSE, FALSE, 0);
    gtk_widget_show(l);
}

static void clear(void)
{
    GList *l = gtk_container_get_children(GTK_CONTAINER(B.box)), *e;
    for (e = l; e; e = e->next)
        gtk_widget_destroy(e->data);
    g_list_free(l);
    g_slist_free(B.labels);
    B.labels = NULL;
    B.follow_btn = NULL;
    B.follows_you = NULL;
    B.tag_info = NULL;
    B.focus_post = NULL;
    g_free(B.oldest);
    B.oldest = NULL;
    g_free(B.account_id);
    B.account_id = NULL;
    g_free(B.acct);
    B.acct = NULL;
    g_free(B.tag);
    B.tag = NULL;
    g_free(B.posts_base);
    B.posts_base = NULL;
    memset(&B.rel, 0, sizeof B.rel);
    gtk_widget_hide(B.more);
    elephant_trim_memory();
}

/* A wrapped label that keeps up with the window's width. */
static GtkWidget *label(const char *markup, gboolean links)
{
    GtkWidget *w = gtk_label_new(NULL);
    char *em = emoji_markup(markup);
    gtk_label_set_markup(GTK_LABEL(w), em);
    g_free(em);
    gtk_label_set_line_wrap(GTK_LABEL(w), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(w), PANGO_WRAP_WORD_CHAR);
    gtk_misc_set_alignment(GTK_MISC(w), 0, 0);
    gtk_widget_set_size_request(w, B.width + POST_AVATAR_SIZE, -1);
    if (links)
        post_connect_links(w);
    B.labels = g_slist_prepend(B.labels, w);
    return w;
}

static void add_posts(GPtrArray *arr, GHashTable *depth)
{
    guint i;
    for (i = 0; i < arr->len; i++) {
        Status *s = g_ptr_array_index(arr, i);
        int d = depth ? GPOINTER_TO_INT(g_hash_table_lookup(depth, s->id)) : 0;
        GtkWidget *p = post_new(s, B.width - d * 14);
        if (d > 0) {
            GtkWidget *al = gtk_alignment_new(0, 0, 1, 1);
            gtk_alignment_set_padding(GTK_ALIGNMENT(al), 0, 0, (guint)d * 14, 0);
            gtk_container_add(GTK_CONTAINER(al), p);
            g_object_set_data(G_OBJECT(al), "depth", GINT_TO_POINTER(d));
            g_object_set_data(G_OBJECT(al), "post", p);
            p = al;
        }
        gtk_box_pack_start(GTK_BOX(B.box), p, FALSE, FALSE, 0);
        gtk_widget_show_all(p);
    }
}

/* ------------------------------------------------------------- people */

static void free_data(gpointer data, GClosure *c)
{
    (void)c;
    g_free(data);
}

static void person_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    browse_profile(data);
}

static GtkWidget *person_row(const ApiAccount *a)
{
    GtkWidget *b = gtk_button_new();
    GtkWidget *hb = gtk_hbox_new(FALSE, 10);
    GtkWidget *l;
    char *m;

    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    gtk_box_pack_start(GTK_BOX(hb), post_avatar(a->avatar, PEOPLE_AVATAR), FALSE, FALSE, 0);
    m = g_markup_printf_escaped("<b>%s</b>\n<span foreground=\"%s\">@%s</span>",
                                a->display_name && *a->display_name ? a->display_name : a->acct,
                                theme_secondary(), a->acct ? a->acct : "");
    l = label(m, FALSE);
    g_free(m);
    gtk_box_pack_start(GTK_BOX(hb), l, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(b), hb);
    g_signal_connect_data(b, "clicked", G_CALLBACK(person_clicked), g_strdup(a->id),
                          free_data, 0);
    return b;
}

static void people_loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    GPtrArray *arr;
    guint i;

    if (!req_current(rq)) {
        g_free(rq);
        return;
    }
    g_free(rq);
    clear();
    if (r->error) {
        char *m = api_error_message(r);
        message(m);
        g_free(m);
        return;
    }
    arr = api_parse_accounts(r->body);
    for (i = 0; i < arr->len; i++) {
        GtkWidget *row = person_row(g_ptr_array_index(arr, i));
        gtk_box_pack_start(GTK_BOX(B.box), row, FALSE, FALSE, 0);
        gtk_widget_show_all(row);
    }
    if (!arr->len)
        message(_("Nobody yet."));
    else if (arr->len >= 80)
        message(_("Showing the first 80."));
    g_ptr_array_unref(arr);
}

/* ------------------------------------------------------- shared pieces */

/* A box with rounded corners and a thin border, like the fields of a
 * profile on the web. The colors come from the theme. */
static void rounded(cairo_t *cr, double x, double y, double w, double h, double r)
{
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
    cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
    cairo_close_path(cr);
}

static gboolean rbox_expose(GtkWidget *w, GdkEventExpose *ev, gpointer data)
{
    GtkStyle *st = gtk_widget_get_style(w);
    GdkColor *fg = &st->fg[GTK_STATE_NORMAL], *bg = &st->base[GTK_STATE_NORMAL];
    gboolean filled = GPOINTER_TO_INT(data);
    GtkAllocation a;
    cairo_t *cr;

    gtk_widget_get_allocation(w, &a);
    cr = gdk_cairo_create(gtk_widget_get_window(w));
    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);
    rounded(cr, a.x + .5, a.y + .5, a.width - 1, a.height - 1, filled ? 6 : 8);
    if (filled) {
        cairo_set_source_rgba(cr, fg->red / 65535., fg->green / 65535., fg->blue / 65535., .12);
        cairo_fill(cr);
    } else {
        cairo_set_source_rgb(cr, bg->red / 65535., bg->green / 65535., bg->blue / 65535.);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, fg->red / 65535., fg->green / 65535., fg->blue / 65535., .22);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    }
    cairo_destroy(cr);
    return FALSE;
}

/* filled: a small badge ("Follows you"); otherwise a bordered box. */
static GtkWidget *rbox(GtkWidget *child, int pad, gboolean filled)
{
    GtkWidget *al = gtk_alignment_new(0, 0, 1, 1);
    gtk_alignment_set_padding(GTK_ALIGNMENT(al), (guint)pad / 2 + 1, (guint)pad / 2 + 1,
                              (guint)pad, (guint)pad);
    gtk_container_add(GTK_CONTAINER(al), child);
    g_signal_connect(al, "expose-event", G_CALLBACK(rbox_expose), GINT_TO_POINTER(filled));
    gtk_widget_set_redraw_on_allocate(al, TRUE);
    return al;
}

static GtkWidget *plain_label(const char *markup)
{
    GtkWidget *l = gtk_label_new(NULL);
    char *em = emoji_markup(markup);
    gtk_label_set_markup(GTK_LABEL(l), em);
    g_free(em);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    return l;
}

/* Posts of a profile or a hashtag, 20 at a time, with "Load older posts". */
static void load_posts(void);

static void posts_loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    GPtrArray *arr;

    if (!req_current(rq)) {
        g_free(rq);
        return;
    }
    g_free(rq);
    gtk_button_set_label(GTK_BUTTON(B.more), _("Load older posts"));
    gtk_widget_set_sensitive(B.more, TRUE);
    if (r->error) {
        char *m = api_error_message(r);
        app_status(_("Could not load: %s"), m);
        g_free(m);
        return;
    }
    arr = api_parse_statuses(r->body, NULL);
    if (!arr)
        return;
    add_posts(arr, NULL);
    if (arr->len) {
        Status *last = g_ptr_array_index(arr, arr->len - 1);
        g_free(B.oldest);
        B.oldest = g_strdup(last->id);
        gtk_widget_show(B.more);
    } else if (B.oldest) {
        gtk_button_set_label(GTK_BUTTON(B.more), _("There are no older posts"));
        gtk_widget_set_sensitive(B.more, FALSE);
    } else {
        message(_("No posts yet."));
    }
    g_ptr_array_unref(arr);
}

static void load_posts(void)
{
    char *path;
    if (!B.posts_base)
        return;
    path = B.oldest
        ? g_strdup_printf("%s%climit=%d&max_id=%s", B.posts_base,
                          strchr(B.posts_base, '?') ? '&' : '?', PAGE_POSTS, B.oldest)
        : g_strdup_printf("%s%climit=%d", B.posts_base,
                          strchr(B.posts_base, '?') ? '&' : '?', PAGE_POSTS);
    gtk_button_set_label(GTK_BUTTON(B.more), _("Loading…"));
    gtk_widget_set_sensitive(B.more, FALSE);
    api_get(path, posts_loaded, req_new(NULL));
    g_free(path);
}

/* ------------------------------------------------------------ profile */

#define BANNER_H   150
#define AVATAR_BIG 88

/* The header picture with the avatar over its bottom left corner, drawn in
 * one area: GTK2 cannot overlap widgets. */
static gboolean banner_expose(GtkWidget *w, GdkEventExpose *ev, gpointer data)
{
    GdkPixbuf *hp = g_object_get_data(G_OBJECT(w), "header");
    GdkPixbuf *ap = g_object_get_data(G_OBJECT(w), "avatar");
    GtkStyle *st = gtk_widget_get_style(w);
    GdkColor *bg = &st->bg[GTK_STATE_NORMAL];
    GtkAllocation a;
    cairo_t *cr;
    double ax = 16, ay = BANNER_H - AVATAR_BIG / 2;

    (void)data;
    gtk_widget_get_allocation(w, &a);
    cr = gdk_cairo_create(gtk_widget_get_window(w));
    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);
    cairo_translate(cr, a.x, a.y);

    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, a.width, BANNER_H);
    cairo_clip(cr);
    if (hp) {   /* cover: fill the strip, cropping what is left over */
        double pw = gdk_pixbuf_get_width(hp), ph = gdk_pixbuf_get_height(hp);
        double s = MAX(a.width / pw, BANNER_H / ph);
        cairo_translate(cr, (a.width - pw * s) / 2, (BANNER_H - ph * s) / 2);
        cairo_scale(cr, s, s);
        gdk_cairo_set_source_pixbuf(cr, hp, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
        cairo_paint(cr);
    } else {
        cairo_pattern_t *g = cairo_pattern_create_linear(0, 0, a.width, BANNER_H);
        cairo_pattern_add_color_stop_rgb(g, 0, 0x63 / 255., 0x64 / 255., 1);
        cairo_pattern_add_color_stop_rgb(g, 1, 0x56 / 255., 0x3a / 255., 0xcc / 255.);
        cairo_set_source(cr, g);
        cairo_paint(cr);
        cairo_pattern_destroy(g);
    }
    cairo_restore(cr);

    /* the avatar, rounded, with a ring of the background color */
    rounded(cr, ax - 4, ay - 4, AVATAR_BIG + 8, AVATAR_BIG + 8, 16);
    cairo_set_source_rgb(cr, bg->red / 65535., bg->green / 65535., bg->blue / 65535.);
    cairo_fill(cr);
    rounded(cr, ax, ay, AVATAR_BIG, AVATAR_BIG, 12);
    if (ap) {
        cairo_save(cr);
        cairo_clip(cr);
        cairo_translate(cr, ax, ay);
        cairo_scale(cr, (double)AVATAR_BIG / gdk_pixbuf_get_width(ap),
                    (double)AVATAR_BIG / gdk_pixbuf_get_height(ap));
        gdk_cairo_set_source_pixbuf(cr, ap, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
    } else {
        cairo_set_source_rgb(cr, .5, .5, .55);
        cairo_fill(cr);
    }
    cairo_destroy(cr);
    return FALSE;
}

static void banner_header_loaded(GdkPixbuf *pb, gpointer data)
{
    GtkWidget *w = data;
    if (pb && gtk_widget_get_parent(w)) {
        g_object_set_data_full(G_OBJECT(w), "header", g_object_ref(pb), g_object_unref);
        gtk_widget_queue_draw(w);
    }
    g_object_unref(w);
}

static void banner_avatar_loaded(GdkPixbuf *pb, gpointer data)
{
    GtkWidget *w = data;
    if (pb && gtk_widget_get_parent(w)) {
        g_object_set_data_full(G_OBJECT(w), "avatar", g_object_ref(pb), g_object_unref);
        gtk_widget_queue_draw(w);
    }
    g_object_unref(w);
}

static GtkWidget *banner_new(const ApiAccount *a)
{
    GtkWidget *w = gtk_drawing_area_new();
    gtk_widget_set_size_request(w, -1, BANNER_H + AVATAR_BIG / 2 + 4);
    g_signal_connect(w, "expose-event", G_CALLBACK(banner_expose), NULL);
    gtk_widget_set_redraw_on_allocate(w, TRUE);
    /* the default header of Mastodon is a "missing" picture: skip it */
    if (a->header && *a->header && !strstr(a->header, "/missing.png") && !strstr(a->header, "missing"))
        net_image(a->header, 1200, 600, banner_header_loaded, g_object_ref(w));
    if (a->avatar && *a->avatar)
        net_image(a->avatar, AVATAR_BIG * 2, AVATAR_BIG * 2, banner_avatar_loaded, g_object_ref(w));
    return w;
}

static void update_profile_buttons(void)
{
    const ApiRelationship *rel = &B.rel;
    if (!B.follow_btn)
        return;
    gtk_button_set_label(GTK_BUTTON(B.follow_btn),
                         rel->blocking ? _("Unblock")
                         : rel->following ? _("Unfollow")
                         : rel->requested ? _("Cancel follow request")
                         : rel->followed_by ? _("Follow back") : _("Follow"));
    gtk_widget_set_sensitive(B.follow_btn, TRUE);
    gtk_widget_show(B.follow_btn);
    if (B.follows_you)
        gtk_widget_set_visible(B.follows_you, rel->followed_by);
}

static void relationship_loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    ApiRelationship rel;

    if (req_current(rq)) {
        if (!r->error && api_parse_relationship(r->body, &rel)) {
            B.rel = rel;
            update_profile_buttons();
        } else if (r->error) {
            char *m = api_error_message(r);
            app_status(_("Could not do it: %s"), m);
            g_free(m);
            if (B.follow_btn)
                gtk_widget_set_sensitive(B.follow_btn, TRUE);
        }
    }
    g_free(rq);
}

/* POST /api/v1/accounts/:id/<what>: follow, unfollow, mute, block... */
static void account_action(const char *what)
{
    Account *acc = app_account();
    char *url;
    if (!acc || !B.account_id)
        return;
    if (B.follow_btn)
        gtk_widget_set_sensitive(B.follow_btn, FALSE);
    url = g_strdup_printf("%s/api/v1/accounts/%s/%s", acc->instance, B.account_id, what);
    net_request("POST", url, acc->token, NULL, relationship_loaded, req_new(NULL));
    g_free(url);
}

static void follow_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    (void)data;
    account_action(B.rel.blocking ? "unblock"
                   : B.rel.following || B.rel.requested ? "unfollow" : "follow");
}

static void dm_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    (void)data;
    if (B.acct)
        compose_mention(B.acct, TRUE);
}

static void menu_mention(GtkMenuItem *i, gpointer d)
{
    (void)i;
    (void)d;
    if (B.acct)
        compose_mention(B.acct, FALSE);
}

static void menu_mute(GtkMenuItem *i, gpointer d)
{
    (void)i;
    (void)d;
    account_action(B.rel.muting ? "unmute" : "mute");
}

static void menu_block(GtkMenuItem *i, gpointer d)
{
    GtkWidget *dlg;
    int r;
    (void)i;
    (void)d;
    if (B.rel.blocking) {
        account_action("unblock");
        return;
    }
    dlg = gtk_message_dialog_new(GTK_WINDOW(B.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                 GTK_BUTTONS_NONE, _("Block @%s?"), B.acct ? B.acct : "");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dlg),
        _("You will not see their posts, they will not see yours and they will stop following you."));
    gtk_dialog_add_buttons(GTK_DIALOG(dlg), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           _("_Block"), GTK_RESPONSE_OK, NULL);
    theme_apply_to(dlg);
    r = gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    if (r == GTK_RESPONSE_OK)
        account_action("block");
}

static void menu_browser(GtkMenuItem *i, gpointer d)
{
    (void)i;
    (void)d;
    if (B.web_url)
        app_open_link(B.web_url);
}

static void menu_copy(GtkMenuItem *i, gpointer d)
{
    (void)i;
    (void)d;
    if (B.web_url) {
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), B.web_url, -1);
        app_status(_("Link copied"));
    }
}

static GtkWidget *menu_add(GtkWidget *menu, const char *text, GCallback cb)
{
    GtkWidget *item = gtk_menu_item_new_with_label(text);
    g_signal_connect(item, "activate", cb, NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    return item;
}

static void more_menu_clicked(GtkButton *b, gpointer data)
{
    GtkWidget *menu = gtk_menu_new();
    char *t;
    (void)b;
    (void)data;
    t = g_strdup_printf(_("Mention @%s"), B.acct ? B.acct : "");
    menu_add(menu, t, G_CALLBACK(menu_mention));
    g_free(t);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    menu_add(menu, B.rel.muting ? _("Unmute") : _("Mute"), G_CALLBACK(menu_mute));
    menu_add(menu, B.rel.blocking ? _("Unblock") : _("Block…"), G_CALLBACK(menu_block));
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    menu_add(menu, _("Open in browser"), G_CALLBACK(menu_browser));
    menu_add(menu, _("Copy link to profile"), G_CALLBACK(menu_copy));
    theme_apply_to(GTK_MENU(menu)->toplevel);
    gtk_widget_show_all(menu);
    g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, 0, gtk_get_current_event_time());
}

static gboolean stat_pressed(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    gboolean followers = GPOINTER_TO_INT(data);
    char *path;
    (void)w;
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 1 || !B.account_id)
        return FALSE;
    path = g_strdup_printf("/api/v1/accounts/%s/%s", B.account_id,
                           followers ? "followers" : "following");
    browse_people(followers ? _("Followers") : _("Following"), path);
    g_free(path);
    return TRUE;
}

/* One column of the numbers row: a small grey title over a bold number. */
static GtkWidget *stat(const char *title, const char *value, int link)
{
    GtkWidget *vb = gtk_vbox_new(FALSE, 0), *l;
    char *m = g_markup_printf_escaped("<small><span foreground=\"%s\">%s</span></small>",
                                      theme_secondary(), title);
    l = plain_label(m);
    g_free(m);
    gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);
    m = g_markup_printf_escaped(link ? "<b><u>%s</u></b>" : "<b>%s</b>", value);
    l = plain_label(m);
    g_free(m);
    gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);
    if (link) {
        GtkWidget *eb = gtk_event_box_new();
        gtk_event_box_set_visible_window(GTK_EVENT_BOX(eb), FALSE);
        gtk_container_add(GTK_CONTAINER(eb), vb);
        gtk_widget_set_tooltip_text(eb, _("See the list"));
        g_signal_connect(eb, "button-press-event", G_CALLBACK(stat_pressed),
                         GINT_TO_POINTER(link == 1));
        return eb;
    }
    return vb;
}

/* Is this account the logged-in one? (local accounts come without @host) */
static gboolean is_me(const ApiAccount *a)
{
    Account *acc = app_account();
    char *user;
    gboolean me;
    if (!acc || !acc->acct || !a->acct)
        return FALSE;
    if (strchr(a->acct, '@'))
        return g_ascii_strcasecmp(a->acct, acc->acct) == 0;
    user = g_strdup(acc->acct);
    if (strchr(user, '@'))
        *strchr(user, '@') = '\0';
    me = g_ascii_strcasecmp(user, a->acct) == 0;
    g_free(user);
    return me;
}

static char *thousands(int n)
{
    return n >= 10000 ? g_strdup_printf("%.1fK", n / 1000.0) : g_strdup_printf("%d", n);
}

static void profile_loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    ApiAccount *a;
    GtkWidget *vb, *hb, *w, *table;
    char *m, *note, *path, *n1, *n2, *n3, *year;
    Account *acc = app_account();
    guint i;

    if (!req_current(rq)) {
        g_free(rq);
        return;
    }
    g_free(rq);
    clear();
    a = r->error ? NULL : api_parse_account(r->body);
    if (!a) {
        char *e = api_error_message(r);
        message(e);
        g_free(e);
        return;
    }
    B.account_id = g_strdup(a->id);
    set_web_url(a->url);
    set_title(a->display_name && *a->display_name ? a->display_name : a->acct);

    /* the full @user@server, also for accounts of our own server */
    if (a->acct && !strchr(a->acct, '@') && acc && acc->acct && strchr(acc->acct, '@'))
        B.acct = g_strconcat(a->acct, strchr(acc->acct, '@'), NULL);
    else
        B.acct = g_strdup(a->acct ? a->acct : "");

    gtk_box_pack_start(GTK_BOX(B.box), banner_new(a), FALSE, FALSE, 0);

    vb = gtk_vbox_new(FALSE, 10);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 14);

    /* name, "Follows you", lock and bot */
    hb = gtk_hbox_new(FALSE, 8);
    m = g_markup_printf_escaped("<span size=\"x-large\"><b>%s</b></span>",
                                a->display_name && *a->display_name ? a->display_name : a->acct);
    w = plain_label(m);
    gtk_label_set_line_wrap(GTK_LABEL(w), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(w), PANGO_WRAP_WORD_CHAR);
    g_free(m);
    gtk_box_pack_start(GTK_BOX(hb), w, FALSE, FALSE, 0);
    B.follows_you = rbox(plain_label(_("<small>\xf0\x9f\x91\x8b Follows you</small>")), 6, TRUE);
    gtk_widget_set_no_show_all(B.follows_you, TRUE);
    gtk_widget_show(gtk_bin_get_child(GTK_BIN(B.follows_you)));
    gtk_box_pack_start(GTK_BOX(hb), B.follows_you, FALSE, FALSE, 0);
    if (a->bot)
        gtk_box_pack_start(GTK_BOX(hb), rbox(plain_label(_("<small>\xf0\x9f\xa4\x96 Bot</small>")), 6, TRUE),
                           FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    m = g_markup_printf_escaped("<span foreground=\"%s\">@%s</span>%s", theme_secondary(), B.acct,
                                a->locked ? "  \xf0\x9f\x94\x92" : "");
    w = plain_label(m);
    gtk_label_set_selectable(GTK_LABEL(w), TRUE);
    g_free(m);
    gtk_box_pack_start(GTK_BOX(vb), w, FALSE, FALSE, 0);

    /* Followers  Following  Posts  Joined */
    table = gtk_hbox_new(TRUE, 12);
    n1 = thousands(a->followers);
    n2 = thousands(a->following);
    n3 = thousands(a->statuses);
    year = a->created_at && strlen(a->created_at) >= 4 ? g_strndup(a->created_at, 4) : g_strdup("?");
    gtk_box_pack_start(GTK_BOX(table), stat(_("Followers"), n1, 1), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(table), stat(_("Following"), n2, 2), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(table), stat(_("Posts"), n3, 0), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(table), stat(_("Joined"), year, 0), TRUE, TRUE, 0);
    g_free(n1);
    g_free(n2);
    g_free(n3);
    g_free(year);
    gtk_box_pack_start(GTK_BOX(vb), table, FALSE, FALSE, 0);

    note = html_to_pango(a->note);
    if (*note)
        gtk_box_pack_start(GTK_BOX(vb), label(note, TRUE), FALSE, FALSE, 0);
    g_free(note);

    /* the fields, each in its box: a small grey name over the value */
    for (i = 0; i < a->fields->len; i++) {
        char *f = g_strdup(g_ptr_array_index(a->fields, i));
        char *tab = strchr(f, '\t');
        if (tab) {
            GtkWidget *fb = gtk_vbox_new(FALSE, 1), *v;
            char *val, *name;
            *tab = '\0';
            name = g_markup_printf_escaped("<small><span foreground=\"%s\">%s</span></small>",
                                           theme_secondary(), f);
            gtk_box_pack_start(GTK_BOX(fb), plain_label(name), FALSE, FALSE, 0);
            val = html_to_pango(tab + 1);
            m = g_strdup_printf("<b>%s</b>", val);
            v = label(m, TRUE);
            gtk_widget_set_size_request(v, B.width + POST_AVATAR_SIZE - 24, -1);
            B.labels = g_slist_remove(B.labels, v);   /* sized by hand */
            gtk_box_pack_start(GTK_BOX(fb), v, FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(vb), rbox(fb, 10, FALSE), FALSE, FALSE, 0);
            g_free(m);
            g_free(val);
            g_free(name);
        }
        g_free(f);
    }

    /* Private mention   Follow   ⋯ */
    if (!is_me(a)) {
        GtkWidget *bb = gtk_hbox_new(FALSE, 8), *b;
        b = gtk_button_new_with_label(_("\xe2\x9c\x89 Private mention"));
        g_signal_connect(b, "clicked", G_CALLBACK(dm_clicked), NULL);
        gtk_box_pack_start(GTK_BOX(bb), b, TRUE, TRUE, 0);
        B.follow_btn = gtk_button_new_with_label(_("Follow"));
        g_signal_connect(B.follow_btn, "clicked", G_CALLBACK(follow_clicked), NULL);
        gtk_widget_set_no_show_all(B.follow_btn, TRUE);
        gtk_widget_set_sensitive(B.follow_btn, FALSE);
        gtk_box_pack_start(GTK_BOX(bb), B.follow_btn, TRUE, TRUE, 0);
        b = gtk_button_new_with_label("\xe2\x8b\xaf");
        gtk_widget_set_tooltip_text(b, _("More: mention, mute, block, link"));
        g_signal_connect(b, "clicked", G_CALLBACK(more_menu_clicked), NULL);
        gtk_box_pack_start(GTK_BOX(bb), b, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 4);
    }

    gtk_box_pack_start(GTK_BOX(B.box), vb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(B.box), gtk_hseparator_new(), FALSE, FALSE, 0);
    gtk_widget_show_all(B.box);

    if (B.follow_btn) {
        path = g_strdup_printf("/api/v1/accounts/relationships?id[]=%s", a->id);
        api_get(path, relationship_loaded, req_new(NULL));
        g_free(path);
    }
    B.posts_base = g_strdup_printf("/api/v1/accounts/%s/statuses?exclude_replies=true", a->id);
    load_posts();
    api_account_free(a);
}

/* ------------------------------------------------------------ hashtag */

static void tag_button_update(void)
{
    if (!B.follow_btn)
        return;
    gtk_button_set_label(GTK_BUTTON(B.follow_btn),
                         B.rel.following ? _("Unfollow hashtag") : _("Follow hashtag"));
    gtk_widget_set_sensitive(B.follow_btn, TRUE);
    gtk_widget_show(B.follow_btn);
}

static void tag_loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    gboolean following;
    int uses, people;

    if (req_current(rq) && !r->error && api_parse_tag(r->body, &following, &uses, &people)) {
        B.rel.following = following;
        tag_button_update();
        if (B.tag_info) {
            char *t = g_strdup_printf(_("%d posts from %d people in the last 7 days"), uses, people);
            char *m = g_markup_printf_escaped("<span foreground=\"%s\">%s</span>", theme_secondary(), t);
            gtk_label_set_markup(GTK_LABEL(B.tag_info), m);
            g_free(m);
            g_free(t);
        }
    }
    g_free(rq);
}

static void tag_follow_clicked(GtkButton *b, gpointer data)
{
    Account *acc = app_account();
    char *url, *esc;
    (void)data;
    if (!acc || !B.tag)
        return;
    gtk_widget_set_sensitive(GTK_WIDGET(b), FALSE);
    esc = g_uri_escape_string(B.tag, NULL, FALSE);
    url = g_strdup_printf("%s/api/v1/tags/%s/%s", acc->instance, esc,
                          B.rel.following ? "unfollow" : "follow");
    net_request("POST", url, acc->token, NULL, tag_loaded, req_new(NULL));
    g_free(url);
    g_free(esc);
}

static void show_tag(const char *tag)
{
    GtkWidget *vb, *w;
    char *m, *esc, *path, *title;
    Account *acc = app_account();

    clear();
    B.tag = g_strdup(tag);
    title = g_strconcat("#", tag, NULL);
    set_title(title);
    if (acc) {
        char *u = g_strdup_printf("%s/tags/%s", acc->instance, tag);
        set_web_url(u);
        g_free(u);
    }
    vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 14);
    m = g_markup_printf_escaped("<span size=\"xx-large\"><b>%s</b></span>", title);
    gtk_box_pack_start(GTK_BOX(vb), plain_label(m), FALSE, FALSE, 0);
    g_free(m);
    B.tag_info = plain_label("");
    gtk_box_pack_start(GTK_BOX(vb), B.tag_info, FALSE, FALSE, 0);
    B.follow_btn = gtk_button_new_with_label(_("Follow hashtag"));
    gtk_widget_set_tooltip_text(B.follow_btn, _("Its posts will also appear in your Home"));
    g_signal_connect(B.follow_btn, "clicked", G_CALLBACK(tag_follow_clicked), NULL);
    gtk_widget_set_no_show_all(B.follow_btn, TRUE);
    w = gtk_alignment_new(0, 0, 0, 0);
    gtk_container_add(GTK_CONTAINER(w), B.follow_btn);
    gtk_box_pack_start(GTK_BOX(vb), w, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(B.box), vb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(B.box), gtk_hseparator_new(), FALSE, FALSE, 0);
    gtk_widget_show_all(B.box);

    esc = g_uri_escape_string(tag, NULL, FALSE);
    path = g_strdup_printf("/api/v1/tags/%s", esc);
    api_get(path, tag_loaded, req_new(NULL));
    g_free(path);
    B.posts_base = g_strdup_printf("/api/v1/timelines/tag/%s", esc);
    load_posts();
    g_free(esc);
    g_free(title);
}

/* ------------------------------------------------------------- thread */

static gboolean scroll_to_focus(gpointer data)
{
    GtkAllocation al;
    GtkAdjustment *adj;
    (void)data;
    if (!B.window || !B.focus_post)
        return FALSE;
    gtk_widget_get_allocation(B.focus_post, &al);
    adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(B.scroll));
    gtk_adjustment_set_value(adj, MIN(al.y - 4, gtk_adjustment_get_upper(adj) -
                                                gtk_adjustment_get_page_size(adj)));
    return FALSE;
}

static void context_loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    Status *main = rq->extra;
    GPtrArray *anc = NULL, *desc = NULL;
    GHashTable *depth;
    GtkWidget *mark, *hb, *p;
    guint i;

    if (!req_current(rq)) {
        status_free(main);
        g_free(rq);
        return;
    }
    g_free(rq);
    clear();
    if (r->error || !api_parse_context(r->body, &anc, &desc)) {
        anc = g_ptr_array_new_with_free_func((GDestroyNotify)status_free);
        desc = g_ptr_array_new_with_free_func((GDestroyNotify)status_free);
    }
    add_posts(anc, NULL);

    /* the post asked for, with a colored bar on its left */
    hb = gtk_hbox_new(FALSE, 0);
    mark = gtk_event_box_new();
    gtk_widget_set_size_request(mark, 4, -1);
    {
        GdkColor c;
        gdk_color_parse("#8c8dff", &c);
        gtk_widget_modify_bg(mark, GTK_STATE_NORMAL, &c);
    }
    gtk_box_pack_start(GTK_BOX(hb), mark, FALSE, FALSE, 0);
    p = post_new(main, B.width - 4);
    gtk_box_pack_start(GTK_BOX(hb), p, TRUE, TRUE, 0);
    g_object_set_data(G_OBJECT(hb), "post", p);
    gtk_box_pack_start(GTK_BOX(B.box), hb, FALSE, FALSE, 0);
    gtk_widget_show_all(hb);
    B.focus_post = hb;

    /* replies, indented by how deep they are in the conversation */
    depth = g_hash_table_new(g_str_hash, g_str_equal);
    g_hash_table_insert(depth, main->id, GINT_TO_POINTER(0));
    for (i = 0; i < desc->len; i++) {
        Status *s = g_ptr_array_index(desc, i);
        int d = s->in_reply_to_id
              ? GPOINTER_TO_INT(g_hash_table_lookup(depth, s->in_reply_to_id)) + 1 : 1;
        g_hash_table_insert(depth, s->id, GINT_TO_POINTER(MIN(d, MAX_DEPTH)));
    }
    if (desc->len) {
        char *t = g_strdup_printf(ngettext("%u reply", "%u replies", desc->len), desc->len);
        GtkWidget *l = gtk_label_new(t);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_misc_set_padding(GTK_MISC(l), 10, 6);
        gtk_box_pack_start(GTK_BOX(B.box), l, FALSE, FALSE, 0);
        gtk_widget_show(l);
        g_free(t);
    }
    /* the depth table points into desc: use it before freeing */
    add_posts(desc, depth);
    g_hash_table_destroy(depth);
    if (anc->len)   /* start at the post asked for, not at the first one */
        g_timeout_add(150, scroll_to_focus, NULL);
    g_ptr_array_unref(anc);
    g_ptr_array_unref(desc);
    status_free(main);
}

static void status_loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    Status *s;
    char *path;

    if (!req_current(rq)) {
        g_free(rq);
        return;
    }
    g_free(rq);
    s = r->error ? NULL : api_parse_status(r->body);
    if (!s) {
        char *m = api_error_message(r);
        clear();
        message(m);
        g_free(m);
        return;
    }
    set_web_url(s->url);
    path = g_strdup_printf("/api/v1/statuses/%s/context", s->id);
    api_get(path, context_loaded, req_new(s));
    g_free(path);
}

/* ------------------------------------------------------------ resolve */

static void resolved(NetResp *r, gpointer data)
{
    Req *rq = data;
    char *url = rq->extra, *sid = NULL, *aid = NULL;

    if (!req_current(rq)) {
        g_free(url);
        g_free(rq);
        return;
    }
    g_free(rq);
    if (!r->error && api_parse_search_hit(r->body, &sid, &aid)) {
        /* the lookup page is replaced by what it found */
        g_ptr_array_remove_index(B.history, B.history->len - 1);
        if (sid)
            browse_thread(sid);
        else
            browse_profile(aid);
    } else {
        app_open_link(url);
        g_ptr_array_remove_index(B.history, B.history->len - 1);
        if (B.history->len)
            show_page();
        else
            gtk_widget_destroy(B.window);
    }
    g_free(sid);
    g_free(aid);
    g_free(url);
}

/* ------------------------------------------------------------- window */

static void show_page(void)
{
    Page *p = top_page();
    char *path, *q;

    if (!p)
        return;
    B.gen++;
    clear();
    set_title(p->title);
    set_web_url(NULL);
    gtk_widget_set_sensitive(B.back, B.history->len > 1);
    message(_("Loading…"));
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(B.scroll)), 0);

    switch (p->kind) {
    case PAGE_PEOPLE:
        path = g_strdup_printf("%s%climit=80", p->arg, strchr(p->arg, '?') ? '&' : '?');
        api_get(path, people_loaded, req_new(NULL));
        g_free(path);
        break;
    case PAGE_PROFILE:
        path = g_strdup_printf("/api/v1/accounts/%s", p->arg);
        api_get(path, profile_loaded, req_new(NULL));
        g_free(path);
        break;
    case PAGE_THREAD:
        path = g_strdup_printf("/api/v1/statuses/%s", p->arg);
        api_get(path, status_loaded, req_new(NULL));
        g_free(path);
        break;
    case PAGE_TAG:
        show_tag(p->arg);
        break;
    case PAGE_RESOLVE:
        q = g_uri_escape_string(p->arg, NULL, FALSE);
        path = g_strdup_printf("/api/v2/search?q=%s&resolve=true&limit=1", q);
        api_get(path, resolved, req_new(g_strdup(p->arg)));
        g_free(path);
        g_free(q);
        break;
    }
}

static void back_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    (void)data;
    if (B.history->len > 1) {
        g_ptr_array_remove_index(B.history, B.history->len - 1);
        show_page();
    }
}

static void web_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    (void)data;
    if (B.web_url)
        app_open_link(B.web_url);
}

static void more_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    (void)data;
    load_posts();
}

static void destroyed(GtkWidget *w, gpointer data)
{
    (void)w;
    (void)data;
    B.window = NULL;
    B.gen++;
    g_slist_free(B.labels);
    B.labels = NULL;
    B.follow_btn = NULL;
    B.focus_post = NULL;
    g_ptr_array_unref(B.history);
    B.history = NULL;
    g_free(B.web_url);
    B.web_url = NULL;
    g_free(B.oldest);
    B.oldest = NULL;
    g_free(B.account_id);
    B.account_id = NULL;
    g_free(B.acct);
    B.acct = NULL;
    g_free(B.tag);
    B.tag = NULL;
    g_free(B.posts_base);
    B.posts_base = NULL;
    B.follows_you = NULL;
    B.tag_info = NULL;
    elephant_trim_memory();
}

static gboolean key_pressed(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
    (void)data;
    if (ev->keyval == GDK_Escape) {
        gtk_widget_destroy(w);
        return TRUE;
    }
    if ((ev->keyval == GDK_BackSpace && !(ev->state & GDK_CONTROL_MASK)) ||
        (ev->keyval == GDK_Left && (ev->state & GDK_MOD1_MASK))) {
        back_clicked(NULL, NULL);
        return TRUE;
    }
    return FALSE;
}

static void resized(GtkWidget *w, GtkAllocation *a, gpointer data)
{
    int width = a->width - POST_AVATAR_SIZE - 8 - 12 - 28;
    GList *l, *e;
    GSList *s;

    (void)w;
    (void)data;
    if (width < 200)
        width = 200;
    if (abs(width - B.width) <= 1)
        return;
    B.width = width;
    l = gtk_container_get_children(GTK_CONTAINER(B.box));
    for (e = l; e; e = e->next) {
        GtkWidget *p = g_object_get_data(G_OBJECT(e->data), "post");
        int d = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(e->data), "depth"));
        if (!p && post_get_id(e->data))
            p = e->data;
        if (p)
            post_set_width(p, width - d * 14);
    }
    g_list_free(l);
    for (s = B.labels; s; s = s->next)
        gtk_widget_set_size_request(s->data, width + POST_AVATAR_SIZE, -1);
}

static void ensure_window(void)
{
    GtkWidget *vbox, *bar, *outer, *align;

    if (B.window) {
        gtk_window_present(GTK_WINDOW(B.window));
        return;
    }
    B.history = g_ptr_array_new_with_free_func(page_free);
    B.width = 420;
    B.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(B.window), 540, 760);
    gtk_window_set_icon_name(GTK_WINDOW(B.window), "elephant");
    g_signal_connect(B.window, "destroy", G_CALLBACK(destroyed), NULL);
    g_signal_connect(B.window, "key-press-event", G_CALLBACK(key_pressed), NULL);

    vbox = gtk_vbox_new(FALSE, 0);
    bar = gtk_hbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(bar), 3);
    B.back = gtk_button_new_from_stock(GTK_STOCK_GO_BACK);
    gtk_button_set_relief(GTK_BUTTON(B.back), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(B.back), FALSE);
    gtk_widget_set_tooltip_text(B.back, _("Back (Backspace)"));
    g_signal_connect(B.back, "clicked", G_CALLBACK(back_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(bar), B.back, FALSE, FALSE, 0);
    B.title = gtk_label_new(NULL);
    gtk_label_set_ellipsize(GTK_LABEL(B.title), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(bar), B.title, TRUE, TRUE, 0);
    B.web = gtk_button_new_with_label(_("Open in browser"));
    gtk_button_set_relief(GTK_BUTTON(B.web), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(B.web), FALSE);
    g_signal_connect(B.web, "clicked", G_CALLBACK(web_clicked), NULL);
    gtk_box_pack_end(GTK_BOX(bar), B.web, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), gtk_hseparator_new(), FALSE, FALSE, 0);

    B.scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(B.scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    outer = gtk_vbox_new(FALSE, 0);
    B.box = gtk_vbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), B.box, FALSE, FALSE, 0);
    B.more = gtk_button_new_with_label(_("Load older posts"));
    g_signal_connect(B.more, "clicked", G_CALLBACK(more_clicked), NULL);
    gtk_widget_set_no_show_all(B.more, TRUE);
    align = gtk_alignment_new(0.5, 0, 0, 0);
    gtk_alignment_set_padding(GTK_ALIGNMENT(align), 8, 16, 0, 0);
    gtk_container_add(GTK_CONTAINER(align), B.more);
    gtk_box_pack_start(GTK_BOX(outer), align, FALSE, FALSE, 0);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(B.scroll), outer);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(B.scroll))),
                                 GTK_SHADOW_NONE);
    g_signal_connect(B.scroll, "size-allocate", G_CALLBACK(resized), NULL);
    gtk_box_pack_start(GTK_BOX(vbox), B.scroll, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(B.window), vbox);
    theme_apply_to(B.window);
    gtk_widget_show_all(B.window);
}

static void push(PageKind kind, const char *arg, const char *title)
{
    Page *p;
    if (!app_account() || !arg || !*arg)
        return;
    ensure_window();
    p = g_new0(Page, 1);
    p->kind = kind;
    p->arg = g_strdup(arg);
    p->title = g_strdup(title);
    g_ptr_array_add(B.history, p);
    show_page();
}

void browse_people(const char *title, const char *api_path)
{
    push(PAGE_PEOPLE, api_path, title);
}

void browse_profile(const char *account_id)
{
    push(PAGE_PROFILE, account_id, _("Profile"));
}

void browse_thread(const char *status_id)
{
    push(PAGE_THREAD, status_id, _("Conversation"));
}

void browse_tag(const char *tag)
{
    push(PAGE_TAG, tag, NULL);
}

void browse_url(const char *url)
{
    push(PAGE_RESOLVE, url, _("Looking it up…"));
}

void browse_close(void)
{
    if (B.window)
        gtk_widget_destroy(B.window);
}
