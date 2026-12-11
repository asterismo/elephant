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

typedef enum { PAGE_PEOPLE, PAGE_PROFILE, PAGE_THREAD, PAGE_RESOLVE } PageKind;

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
    GtkWidget *follow_btn;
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
    B.focus_post = NULL;
    g_free(B.oldest);
    B.oldest = NULL;
    g_free(B.account_id);
    B.account_id = NULL;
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

/* ------------------------------------------------------------ profile */

static void set_follow_button(const ApiRelationship *rel)
{
    if (!B.follow_btn)
        return;
    gtk_button_set_label(GTK_BUTTON(B.follow_btn),
                         rel->following ? _("Unfollow")
                         : rel->requested ? _("Cancel follow request")
                         : rel->followed_by ? _("Follow back") : _("Follow"));
    g_object_set_data(G_OBJECT(B.follow_btn), "following",
                      GINT_TO_POINTER(rel->following || rel->requested));
    gtk_widget_set_sensitive(B.follow_btn, TRUE);
    gtk_widget_show(B.follow_btn);
}

static void relationship_loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    ApiRelationship rel;

    if (req_current(rq)) {
        if (!r->error && api_parse_relationship(r->body, &rel))
            set_follow_button(&rel);
        else if (r->error) {
            char *m = api_error_message(r);
            app_status(_("Could not do it: %s"), m);
            g_free(m);
            if (B.follow_btn)
                gtk_widget_set_sensitive(B.follow_btn, TRUE);
        }
    }
    g_free(rq);
}

static void follow_clicked(GtkButton *b, gpointer data)
{
    Account *acc = app_account();
    gboolean following = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "following"));
    char *url;

    (void)data;
    if (!acc || !B.account_id)
        return;
    gtk_widget_set_sensitive(GTK_WIDGET(b), FALSE);
    url = g_strdup_printf("%s/api/v1/accounts/%s/%s", acc->instance, B.account_id,
                          following ? "unfollow" : "follow");
    net_request("POST", url, acc->token, NULL, relationship_loaded, req_new(NULL));
    g_free(url);
}

static void load_profile_posts(void);

static void profile_posts_loaded(NetResp *r, gpointer data)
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

static void load_profile_posts(void)
{
    char *path;
    if (!B.account_id)
        return;
    path = B.oldest
        ? g_strdup_printf("/api/v1/accounts/%s/statuses?limit=%d&exclude_replies=true&max_id=%s",
                          B.account_id, PAGE_POSTS, B.oldest)
        : g_strdup_printf("/api/v1/accounts/%s/statuses?limit=%d&exclude_replies=true",
                          B.account_id, PAGE_POSTS);
    gtk_button_set_label(GTK_BUTTON(B.more), _("Loading…"));
    gtk_widget_set_sensitive(B.more, FALSE);
    api_get(path, profile_posts_loaded, req_new(NULL));
    g_free(path);
}

static gboolean counts_link(GtkLabel *l, const char *uri, gpointer data)
{
    char *path, *title;
    (void)l;
    (void)data;
    if (!B.account_id)
        return TRUE;
    if (strcmp(uri, "elephant:followers") == 0 || strcmp(uri, "elephant:following") == 0) {
        gboolean followers = uri[9] == 'f' && uri[15] == 'r';
        path = g_strdup_printf("/api/v1/accounts/%s/%s", B.account_id,
                               followers ? "followers" : "following");
        title = g_strdup(followers ? _("Followers") : _("Following"));
        browse_people(title, path);
        g_free(title);
        g_free(path);
    }
    return TRUE;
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

static void profile_loaded(NetResp *r, gpointer data)
{
    Req *rq = data;
    ApiAccount *a;
    GtkWidget *hb, *vb, *w, *bb;
    char *m, *full_acct, *note, *path;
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
        full_acct = g_strconcat(a->acct, strchr(acc->acct, '@'), NULL);
    else
        full_acct = g_strdup(a->acct ? a->acct : "");

    vb = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 10);

    hb = gtk_hbox_new(FALSE, 12);
    gtk_box_pack_start(GTK_BOX(hb), post_avatar(a->avatar, PROFILE_AVATAR), FALSE, FALSE, 0);
    m = g_markup_printf_escaped("<big><b>%s</b></big>\n<span foreground=\"%s\">@%s</span>%s%s",
                                a->display_name && *a->display_name ? a->display_name : a->acct,
                                theme_secondary(), full_acct,
                                a->locked ? "  \xf0\x9f\x94\x92" : "",
                                a->bot ? "  \xf0\x9f\xa4\x96" : "");
    w = label(m, FALSE);
    gtk_widget_set_size_request(w, B.width - PROFILE_AVATAR + POST_AVATAR_SIZE - 12, -1);
    g_free(m);
    gtk_box_pack_start(GTK_BOX(hb), w, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);

    note = html_to_pango(a->note);
    if (*note)
        gtk_box_pack_start(GTK_BOX(vb), label(note, TRUE), FALSE, FALSE, 0);
    g_free(note);

    for (i = 0; i < a->fields->len; i++) {
        char *f = g_strdup(g_ptr_array_index(a->fields, i));
        char *tab = strchr(f, '\t'), *val, *name;
        if (tab) {
            *tab = '\0';
            val = html_to_pango(tab + 1);
            name = g_markup_escape_text(f, -1);
            m = g_strdup_printf("<span foreground=\"%s\"><b>%s</b></span>   %s",
                                theme_secondary(), name, val);
            gtk_box_pack_start(GTK_BOX(vb), label(m, TRUE), FALSE, FALSE, 0);
            g_free(m);
            g_free(name);
            g_free(val);
        }
        g_free(f);
    }

    m = g_strdup_printf(_("%d posts    <a href=\"elephant:following\">%d following</a>    "
                          "<a href=\"elephant:followers\">%d followers</a>"),
                        a->statuses, a->following, a->followers);
    w = label(m, FALSE);
    g_signal_connect(w, "activate-link", G_CALLBACK(counts_link), NULL);
    g_free(m);
    gtk_box_pack_start(GTK_BOX(vb), w, FALSE, FALSE, 0);

    bb = gtk_hbox_new(FALSE, 6);
    if (!is_me(a)) {
        B.follow_btn = gtk_button_new_with_label(_("Follow"));
        g_signal_connect(B.follow_btn, "clicked", G_CALLBACK(follow_clicked), NULL);
        gtk_widget_set_no_show_all(B.follow_btn, TRUE);
        gtk_widget_set_sensitive(B.follow_btn, FALSE);
        gtk_box_pack_start(GTK_BOX(bb), B.follow_btn, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(B.box), vb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(B.box), gtk_hseparator_new(), FALSE, FALSE, 4);
    gtk_widget_show_all(B.box);

    if (B.follow_btn) {
        path = g_strdup_printf("/api/v1/accounts/relationships?id[]=%s", a->id);
        api_get(path, relationship_loaded, req_new(NULL));
        g_free(path);
    }
    load_profile_posts();
    g_free(full_acct);
    api_account_free(a);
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
    load_profile_posts();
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

void browse_url(const char *url)
{
    push(PAGE_RESOLVE, url, _("Looking it up…"));
}

void browse_close(void)
{
    if (B.window)
        gtk_widget_destroy(B.window);
}
