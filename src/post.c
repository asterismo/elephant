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
#include "browse.h"
#include "compose.h"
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
#define URI_REPLY     "elephant:reply"
#define URI_BOOST     "elephant:boost"
#define URI_FAV       "elephant:fav"
#define URI_QUOTE     "elephant:quote"
#define URI_THREAD    "elephant:thread"     /* the number of replies */
#define URI_FAVS      "elephant:favs"       /* the number of favorites */
#define URI_BOOSTS    "elephant:boosts"     /* the number of boosts */
#define URI_PROFILE   "elephant:profile"

/* The footer symbols, a bit bigger than its small text (the footer is in
 * <small>: two <big> leave them about 1.2 times the normal size). */
#define SYM_BIG(s)    "<big><big>" s "</big></big>"

#define COLOR_FAV     "#e0a10b"   /* favorited: gold, like Mastodon */
#define COLOR_BOOST   "#5b9cf2"   /* boosted */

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

static void load_avatar_size(GtkWidget *img, const char *url, int size)
{
    GdkPixbuf *pb;
    AvatarReq *r;
    char *key;

    if (!avatar_cache)
        avatar_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    if (!url || !*url)
        return;
    key = g_strdup_printf("%c%d %s", view_get() == VIEW_STYLED ? 'r' : 's', size, url);
    pb = g_hash_table_lookup(avatar_cache, key);
    if (pb) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(img), pb);
        g_free(key);
        return;
    }
    r = g_new0(AvatarReq, 1);
    r->img = g_object_ref(img);
    r->key = key;
    net_image(url, size, size, avatar_loaded, r);
}

static void load_avatar(GtkWidget *img, const char *url)
{
    load_avatar_size(img, url, POST_AVATAR_SIZE);
}

GtkWidget *post_avatar(const char *url, int size)
{
    GtkWidget *img = gtk_image_new();
    gtk_widget_set_size_request(img, size, size);
    load_avatar_size(img, url, size);
    return img;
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

/* Everything the footer of a post needs: counters, state of the actions
 * and what a reply or a translation uses. Kept on the footer label. */
typedef struct {
    char *id, *url, *acct, *visibility, *spoiler, *mentions, *excerpt;
    int replies, reblogs, favs, quotes;
    char *quote_policy;          /* NULL: the server has no quotes */
    gboolean favourited, reblogged;
    gboolean translatable, translated, translating, busy;
    GtkWidget *content;          /* the text label, for translations */
} Footer;

static void footer_free(gpointer p)
{
    Footer *f = p;
    g_free(f->id);
    g_free(f->url);
    g_free(f->acct);
    g_free(f->visibility);
    g_free(f->spoiler);
    g_free(f->mentions);
    g_free(f->excerpt);
    g_free(f->quote_policy);
    g_free(f);
}

static gboolean can_boost(const Footer *f)
{
    return !f->visibility || strcmp(f->visibility, "public") == 0 ||
           strcmp(f->visibility, "unlisted") == 0;
}

static gboolean can_quote(const Footer *f)
{
    return f->quote_policy && can_boost(f) && strcmp(f->quote_policy, "denied") != 0;
}

/* ↩ 3   ↻ 5   ❝ 1   ★ 2   Open   Translate */
static void set_footer(GtkWidget *w)
{
    Footer *f = g_object_get_data(G_OBJECT(w), "footer");
    const char *grey = theme_secondary();
    GString *m = g_string_new("<small>");

    /* Each action is two links: the symbol does it, the number shows who
     * (or the conversation). Every link has a single style inside: GTK2
     * mixes up the links of a label when one link has several (a bigger
     * symbol and a normal number), and a click could land on another one. */
    g_string_append_printf(m, "<a href=\"" URI_REPLY "\"><span foreground=\"%s\">" SYM_BIG("\xe2\x86\xa9") "</span></a> "
                           "<a href=\"" URI_THREAD "\"><span foreground=\"%s\">%d</span></a>    ",
                           grey, grey, f->replies);
    if (can_boost(f))
        g_string_append_printf(m, "<a href=\"" URI_BOOST "\"><span foreground=\"%s\">" SYM_BIG("\xe2\x86\xbb") "</span></a> "
                               "<a href=\"" URI_BOOSTS "\"><span foreground=\"%s\">%d</span></a>    ",
                               f->reblogged ? COLOR_BOOST : grey,
                               f->reblogged ? COLOR_BOOST : grey, f->reblogs);
    else   /* followers-only and direct posts cannot be boosted */
        g_string_append_printf(m, "<span foreground=\"%s\">\xf0\x9f\x94\x92 %d</span>    ",
                               grey, f->reblogs);
    /* quote: a separate action, as Mastodon 4.5 offers it under the boost */
    if (f->quote_policy) {
        if (can_quote(f))
            g_string_append_printf(m, "<a href=\"" URI_QUOTE "\"><span foreground=\"%s\">" "<big>" SYM_BIG("\xe2\x9d\x9d") "</big>" "</span></a> "
                                   "<span foreground=\"%s\">%d</span>    ", grey, grey, f->quotes);
        else   /* the author does not allow it: shown, not clickable */
            g_string_append_printf(m, "<span foreground=\"%s\" strikethrough=\"true\">"
                                   "" "<big>" SYM_BIG("\xe2\x9d\x9d") "</big>" " %d</span>    ", grey, f->quotes);
    }
    g_string_append_printf(m, "<a href=\"" URI_FAV "\"><span foreground=\"%s\">" SYM_BIG("\xe2\x98\x85") "</span></a> "
                           "<a href=\"" URI_FAVS "\"><span foreground=\"%s\">%d</span></a>",
                           f->favourited ? COLOR_FAV : grey,
                           f->favourited ? COLOR_FAV : grey, f->favs);
    if (f->url && *f->url) {
        char *link = g_markup_printf_escaped("    <a href=\"%s\">%s</a>", f->url, _("Open"));
        g_string_append(m, link);
        g_free(link);
    }
    if (f->translatable)
        g_string_append_printf(m, "    %s%s%s",
                               f->translating ? "" : "<a href=\"" URI_TRANSLATE "\">",
                               f->translating ? _("Translating…")
                                              : f->translated ? _("Show original") : _("Translate"),
                               f->translating ? "" : "</a>");
    g_string_append(m, "</small>");
    {
        char *em = emoji_markup(m->str);
        gtk_label_set_markup(GTK_LABEL(w), em);
        g_free(em);
    }
    g_string_free(m, TRUE);
}

/* ---- translate ---- */

static void translated(NetResp *r, gpointer data)
{
    GtkWidget *w = data;
    Footer *f = g_object_get_data(G_OBJECT(w), "footer");
    char *content = r->error ? NULL : api_get_string(r->body, "content");

    f->translating = FALSE;
    if (content && f->content) {
        char *lang = api_get_string(r->body, "detected_source_language");
        char *prov = api_get_string(r->body, "provider");
        char *markup = html_to_pango(content);
        char *note_text = g_strdup_printf(_("Translated from %s with %s"),
                                          lang ? lang : "?", prov ? prov : "?");
        char *note_esc = g_markup_escape_text(note_text, -1);
        char *full = g_strdup_printf("%s\n\n<small><span foreground=\"%s\"><i>%s</i></span></small>",
                                     markup, theme_secondary(), note_esc);
        char *em = emoji_markup(full);

        gtk_label_set_markup(GTK_LABEL(f->content), em);
        f->translated = TRUE;
        g_free(em);
        g_free(full);
        g_free(note_esc);
        g_free(note_text);
        g_free(markup);
        g_free(lang);
        g_free(prov);
    } else {
        char *m = api_error_message(r);
        app_status(_("Could not translate: %s"), m);
        g_free(m);
    }
    g_free(content);
    set_footer(w);
    g_object_unref(w);
}

static void toggle_translation(GtkWidget *w, Footer *f)
{
    Account *acc = app_account();
    char *url;

    if (!f->content || f->translating)
        return;
    if (f->translated) {
        char *em = emoji_markup(g_object_get_data(G_OBJECT(f->content), "original"));
        gtk_label_set_markup(GTK_LABEL(f->content), em);
        g_free(em);
        f->translated = FALSE;
        set_footer(w);
        return;
    }
    if (!acc)
        return;
    f->translating = TRUE;
    set_footer(w);
    url = g_strdup_printf("%s/api/v1/statuses/%s/translate", acc->instance, f->id);
    net_request("POST", url, acc->token, NULL, translated, g_object_ref(w));
    g_free(url);
}

/* ---- favorite and boost ---- */

static void action_done(NetResp *r, gpointer data)
{
    GtkWidget *w = data;
    Footer *f = g_object_get_data(G_OBJECT(w), "footer");
    Status *st = r->error ? NULL : api_parse_status(r->body);

    f->busy = FALSE;
    if (st) {
        /* /reblog answers with the boost; the post is inside it */
        const Status *s = st->reblog ? st->reblog : st;
        f->favs = s->favourites;
        f->quotes = s->quotes;
        f->reblogs = s->reblogs;
        f->replies = s->replies;
        f->favourited = s->favourited;
        f->reblogged = s->reblogged;
        status_free(st);
    } else {
        char *m = api_error_message(r);
        app_status(_("Could not do it: %s"), m);
        g_free(m);
    }
    set_footer(w);
    g_object_unref(w);
}

static void toggle_action(GtkWidget *w, Footer *f, gboolean fav)
{
    Account *acc = app_account();
    char *url;

    if (!acc || f->busy || !f->id)
        return;
    f->busy = TRUE;
    url = g_strdup_printf("%s/api/v1/statuses/%s/%s", acc->instance, f->id,
                          fav ? (f->favourited ? "unfavourite" : "favourite")
                              : (f->reblogged ? "unreblog" : "reblog"));
    /* shown at once; corrected with the server's answer */
    if (fav) {
        f->favs += f->favourited ? -1 : 1;
        f->favourited = !f->favourited;
    } else {
        f->reblogs += f->reblogged ? -1 : 1;
        f->reblogged = !f->reblogged;
    }
    set_footer(w);
    net_request("POST", url, acc->token, NULL, action_done, g_object_ref(w));
    g_free(url);
}

static void reply_to(Footer *f)
{
    ComposeReply r;

    memset(&r, 0, sizeof r);
    r.id = f->id;
    r.acct = f->acct;
    r.mentions = f->mentions;
    r.visibility = f->visibility;
    r.spoiler = f->spoiler;
    r.excerpt = f->excerpt;
    compose_reply(&r);
}

static void quote(Footer *f)
{
    ComposeReply r;

    memset(&r, 0, sizeof r);
    r.id = f->id;
    r.acct = f->acct;
    r.excerpt = f->excerpt;
    r.manual = strcmp(f->quote_policy, "automatic") != 0;
    compose_quote(&r);
}

static gboolean link_activated(GtkLabel *l, const char *uri, gpointer data)
{
    Footer *f = g_object_get_data(G_OBJECT(l), "footer");
    (void)data;

    if (f && strcmp(uri, URI_TRANSLATE) == 0)
        toggle_translation(GTK_WIDGET(l), f);
    else if (f && strcmp(uri, URI_FAV) == 0)
        toggle_action(GTK_WIDGET(l), f, TRUE);
    else if (f && strcmp(uri, URI_BOOST) == 0)
        toggle_action(GTK_WIDGET(l), f, FALSE);
    else if (f && strcmp(uri, URI_REPLY) == 0)
        reply_to(f);
    else if (f && strcmp(uri, URI_QUOTE) == 0 && can_quote(f))
        quote(f);
    else if (f && strcmp(uri, URI_THREAD) == 0)
        browse_thread(f->id);
    else if (f && (strcmp(uri, URI_FAVS) == 0 || strcmp(uri, URI_BOOSTS) == 0)) {
        gboolean favs = strcmp(uri, URI_FAVS) == 0;
        char *path = g_strdup_printf("/api/v1/statuses/%s/%s", f->id,
                                     favs ? "favourited_by" : "reblogged_by");
        browse_people(favs ? _("Favorited by") : _("Boosted by"), path);
        g_free(path);
    } else
        post_open_link(GTK_WIDGET(l), uri);
    return TRUE;
}

void post_connect_links(GtkWidget *label)
{
    g_signal_connect(label, "activate-link", G_CALLBACK(link_activated), NULL);
}

/* Does this look like a post or a profile on a fediverse server?
 * Only those are looked up by our server: asking it to resolve any link
 * would make it fetch news sites and the like. */
static gboolean fediverse_link(const char *uri)
{
    static GRegex *re;
    if (!re)
        re = g_regex_new("^https?://[^/]+/("
                         "@[^/]+(/[0-9]+)?/?"                 /* Mastodon, GoToSocial */
                         "|users/[^/]+(/statuses/[0-9A-Za-z]+)?/?" /* ActivityPub ids */
                         "|notice/[0-9A-Za-z]+"               /* Pleroma, Akkoma */
                         "|objects/[-0-9a-f]+"                /* Pleroma objects */
                         "|notes/[0-9a-z]+"                   /* Misskey */
                         "|p/[^/]+/[0-9]+"                    /* Pixelfed */
                         ")([?#].*)?$", G_REGEX_OPTIMIZE, 0, NULL);
    return re && g_regex_match(re, uri, 0, NULL);
}

/* The tag of a hashtag link (https://server/tags/astro, /tag/ in Pleroma),
 * or NULL. Any server's hashtag shows our server's posts with that tag. */
static char *hashtag_of(const char *uri)
{
    static GRegex *re;
    GMatchInfo *mi = NULL;
    char *tag = NULL;

    if (!re)
        re = g_regex_new("^https?://[^/]+/tags?/([^/?#]+)/?([?#].*)?$", G_REGEX_OPTIMIZE, 0, NULL);
    if (re && g_regex_match(re, uri, 0, &mi)) {
        char *raw = g_match_info_fetch(mi, 1);
        tag = g_uri_unescape_string(raw, NULL);
        g_free(raw);
    }
    if (mi)
        g_match_info_free(mi);
    return tag;
}

void post_open_link(GtkWidget *from, const char *uri)
{
    GtkWidget *w;

    if (g_str_has_prefix(uri, "elephant:")) {
        if (strcmp(uri, URI_PROFILE) == 0)
            for (w = from; w; w = gtk_widget_get_parent(w))
                if (g_object_get_data(G_OBJECT(w), "account-id")) {
                    browse_profile(g_object_get_data(G_OBJECT(w), "account-id"));
                    break;
                }
        return;
    }
    /* a mention: the post knows the account's id on our server */
    for (w = from; w; w = gtk_widget_get_parent(w)) {
        GHashTable *map = g_object_get_data(G_OBJECT(w), "mention-map");
        if (map) {
            const char *id = g_hash_table_lookup(map, uri);
            if (id) {
                browse_profile(id);
                return;
            }
            break;
        }
    }
    {
        char *tag = hashtag_of(uri);
        if (tag) {
            browse_tag(tag);
            g_free(tag);
            return;
        }
    }
    if (fediverse_link(uri))
        browse_url(uri);
    else
        app_open_link(uri);
}

/* "@author @other " for a reply, without me and without repeats. */
static char *reply_mentions(const Status *s)
{
    Account *acc = app_account();
    char *me = acc && acc->acct ? g_strdup(acc->acct) : g_strdup("");
    char *me_user = g_strdup(me), *at = strchr(me_user, '@');
    GString *out = g_string_new(NULL);
    GPtrArray *all = g_ptr_array_new();
    guint i, j;

    if (at)
        *at = '\0';
    if (s->acct)
        g_ptr_array_add(all, s->acct);
    for (i = 0; s->mentions && i < s->mentions->len; i++)
        g_ptr_array_add(all, g_ptr_array_index(s->mentions, i));
    for (i = 0; i < all->len; i++) {
        const char *a = g_ptr_array_index(all, i);
        gboolean dup = FALSE;
        if (strcmp(a, me) == 0 || strcmp(a, me_user) == 0)
            continue;
        for (j = 0; j < i; j++)
            if (strcmp(a, (const char *)g_ptr_array_index(all, j)) == 0)
                dup = TRUE;
        if (!dup)
            g_string_append_printf(out, "@%s ", a);
    }
    g_ptr_array_free(all, TRUE);
    g_free(me_user);
    g_free(me);
    return g_string_free(out, FALSE);
}

/* ------------------------------------------------------------- media */

static gint by_index(gconstpointer a, gconstpointer b)
{
    return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a), "media-index")) -
           GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "media-index"));
}

/* A picture opens with the other pictures of the post, in one window
 * with arrows. w: the clicked thumbnail or button. */
static void open_media(GtkWidget *w, const Media *m)
{
    if (strcmp(m->type, "image") == 0) {
        GtkWidget *parent = gtk_widget_get_parent(w);
        GList *kids = parent ? gtk_container_get_children(GTK_CONTAINER(parent)) : NULL, *l;
        GPtrArray *urls = g_ptr_array_new(), *alts = g_ptr_array_new();
        int start = 0;

        kids = g_list_sort(kids, by_index);
        for (l = kids; l; l = l->next) {
            const Media *o = g_object_get_data(G_OBJECT(l->data), "media");
            if (!o || strcmp(o->type, "image") != 0 || !o->url)
                continue;
            if (o == m)
                start = (int)urls->len;
            g_ptr_array_add(urls, o->url);
            g_ptr_array_add(alts, o->description);
        }
        g_list_free(kids);
        if (urls->len)
            viewer_show_gallery((const char *const *)urls->pdata,
                                (const char *const *)alts->pdata, (int)urls->len, start);
        else
            viewer_show(m->url, m->description);
        g_ptr_array_free(urls, TRUE);
        g_ptr_array_free(alts, TRUE);
    } else if (strcmp(m->type, "video") == 0 || strcmp(m->type, "gifv") == 0 ||
             strcmp(m->type, "audio") == 0)
        app_play_media(m->url);
    else
        app_open_link(m->url);
}

static gboolean media_clicked(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    if (ev->button != 1)
        return FALSE;
    open_media(w, data);
    return TRUE;
}

static void media_button_clicked(GtkButton *b, gpointer data)
{
    open_media(GTK_WIDGET(b), data);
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
        g_object_set_data(G_OBJECT(b), "media-index", GINT_TO_POINTER(i));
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
        g_object_set_data(G_OBJECT(ev), "media-index", GINT_TO_POINTER(i));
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

/* A background tint as a visual help: new followers a little greener,
 * private messages a little redder. The tint is mixed with the theme's own
 * color, so it works with System, Light and Dark. */
typedef enum { TINT_NONE, TINT_FOLLOW, TINT_DIRECT } Tint;

static void tinted(const GdkColor *c, Tint tint, double *r, double *g, double *b)
{
    static const double hue[3][3] = { { 0, 0, 0 },
                                      { 0.20, 0.72, 0.40 },     /* green */
                                      { 0.88, 0.24, 0.27 } };   /* red   */
    double lum = (0.3 * c->red + 0.59 * c->green + 0.11 * c->blue) / 65535.0;
    double f = tint == TINT_NONE ? 0 : lum > 0.5 ? 0.11 : 0.16;

    *r = c->red / 65535.0 * (1 - f) + hue[tint][0] * f;
    *g = c->green / 65535.0 * (1 - f) + hue[tint][1] * f;
    *b = c->blue / 65535.0 * (1 - f) + hue[tint][2] * f;
}

static gboolean card_expose(GtkWidget *w, GdkEventExpose *ev, gpointer data)
{
    GtkStyle *st = gtk_widget_get_style(w);
    GdkColor *fill = &st->base[GTK_STATE_NORMAL];
    Tint tint = (Tint)GPOINTER_TO_INT(data);
    double lum = (0.3 * fill->red + 0.59 * fill->green + 0.11 * fill->blue) / 65535.0;
    double k = lum > 0.5 ? 0.86 : 1.25;   /* border a bit darker / lighter */
    double r, g, b;
    GtkAllocation a;
    cairo_t *cr;

    gtk_widget_get_allocation(w, &a);
    cr = gdk_cairo_create(gtk_widget_get_window(w));
    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);
    rounded_rect(cr, a.x + 0.5, a.y + 0.5, a.width - 1, a.height - 1, CARD_RADIUS);
    tinted(fill, tint, &r, &g, &b);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, MIN(1.0, r * k), MIN(1.0, g * k), MIN(1.0, b * k));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    cairo_destroy(cr);
    return FALSE;   /* now GTK draws the contents on top */
}

/* Classic posts have no card: the tint fills the whole row. */
static gboolean row_expose(GtkWidget *w, GdkEventExpose *ev, gpointer data)
{
    GtkStyle *st = gtk_widget_get_style(w);
    double r, g, b;
    GtkAllocation a;
    cairo_t *cr;

    gtk_widget_get_allocation(w, &a);
    cr = gdk_cairo_create(gtk_widget_get_window(w));
    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);
    tinted(&st->bg[GTK_STATE_NORMAL], (Tint)GPOINTER_TO_INT(data), &r, &g, &b);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_rectangle(cr, a.x, a.y, a.width, a.height);
    cairo_fill(cr);
    cairo_destroy(cr);
    return FALSE;
}

static Tint tint_of(const Status *st)
{
    const Status *s = st->reblog ? st->reblog : st;
    if (st->notif_type && (strcmp(st->notif_type, "follow") == 0 ||
                           strcmp(st->notif_type, "follow_request") == 0))
        return TINT_FOLLOW;
    if (s->visibility && strcmp(s->visibility, "direct") == 0)
        return TINT_DIRECT;
    return TINT_NONE;
}

/* Puts content on a card (styled) or returns a classic post. The returned
 * widget is the one the timeline keeps. */
static GtkWidget *wrap_inner(GtkWidget *content, Tint tint);

/* The font chosen in Preferences reaches the posts through this name. */
static GtkWidget *wrap(GtkWidget *content, Tint tint)
{
    GtkWidget *w = wrap_inner(content, tint);
    gtk_widget_set_name(w, "elephant-post");
    return w;
}

static GtkWidget *wrap_inner(GtkWidget *content, Tint tint)
{
    GtkWidget *outer, *card;

    if (view_get() == VIEW_CLASSIC) {
        outer = gtk_vbox_new(FALSE, 0);
        gtk_container_set_border_width(GTK_CONTAINER(content), 6);
        gtk_box_pack_start(GTK_BOX(outer), content, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(outer), gtk_hseparator_new(), FALSE, FALSE, 0);
        if (tint != TINT_NONE) {
            g_signal_connect(content, "expose-event", G_CALLBACK(row_expose),
                             GINT_TO_POINTER(tint));
            gtk_widget_set_redraw_on_allocate(content, TRUE);
        }
        return outer;
    }
    card = gtk_alignment_new(0, 0, 1, 1);
    gtk_alignment_set_padding(GTK_ALIGNMENT(card), CARD_PAD, CARD_PAD, CARD_PAD, CARD_PAD);
    gtk_container_add(GTK_CONTAINER(card), content);
    g_signal_connect(card, "expose-event", G_CALLBACK(card_expose), GINT_TO_POINTER(tint));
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

/* The avatar and the name open the author's profile inside Elephant. */
static gboolean profile_pressed(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    (void)w;
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 1)
        return FALSE;
    browse_profile(data);
    return TRUE;
}

static void free_data(gpointer data, GClosure *c)
{
    (void)c;
    g_free(data);
}

static GtkWidget *clickable(GtkWidget *child, const char *account_id)
{
    GtkWidget *eb;
    if (!account_id)
        return child;
    eb = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(eb), FALSE);
    gtk_container_add(GTK_CONTAINER(eb), child);
    gtk_widget_set_tooltip_text(eb, _("Open the profile"));
    g_signal_connect_data(eb, "button-press-event", G_CALLBACK(profile_pressed),
                          g_strdup(account_id), free_data, 0);
    return eb;
}

/* A notification without a post (follow, sign-up...): avatar and name. */
static GtkWidget *account_row(GtkWidget *post, const Status *st, int text_width)
{
    GtkWidget *hbox = gtk_hbox_new(FALSE, 8);
    GtkWidget *avatar = gtk_image_new();
    GtkWidget *w;
    char *markup, *when, *full;

    gtk_widget_set_size_request(avatar, POST_AVATAR_SIZE, POST_AVATAR_SIZE);
    gtk_box_pack_start(GTK_BOX(hbox), clickable(avatar, st->account_id), FALSE, FALSE, 0);
    load_avatar(avatar, st->avatar);
    when = relative_time(st->created_at, &full);
    if (st->account_id)
        markup = g_markup_printf_escaped(
            "<b>%s</b>\n<span foreground=\"%s\">@%s \xc2\xb7 %s</span>  "
            "<small><a href=\"" URI_PROFILE "\">%s</a></small>",
            best_name(st), theme_secondary(), st->acct ? st->acct : "", when,
            _("Profile"));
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
    GtkWidget *post = wrap(content, tint_of(st));
    GtkWidget *hbox, *avatar, *aalign, *col, *body, *w, *content_label = NULL;
    char *markup, *when, *full, *top = NULL;

    g_object_set_data_full(G_OBJECT(post), "post-id", g_strdup(st->id), g_free);
    /* for links: who wrote it, and the ids of the accounts it mentions */
    if (s->account_id || st->account_id)
        g_object_set_data_full(G_OBJECT(post), "account-id",
                               g_strdup(st->notif_type && !st->reblog ? st->account_id
                                                                     : s->account_id),
                               g_free);
    if (s->mention_urls && s->mention_urls->len) {
        GHashTable *map = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
        guint i;
        for (i = 0; i < s->mention_urls->len; i++) {
            const char *u = g_ptr_array_index(s->mention_urls, i);
            const char *id = g_ptr_array_index(s->mention_ids, i);
            if (u && id)
                g_hash_table_insert(map, g_strdup(u), g_strdup(id));
        }
        g_object_set_data_full(G_OBJECT(post), "mention-map", map,
                               (GDestroyNotify)g_hash_table_destroy);
    }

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
    gtk_container_add(GTK_CONTAINER(aalign), clickable(avatar, s->account_id));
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
    gtk_box_pack_start(GTK_BOX(col), clickable(w, s->account_id), FALSE, FALSE, 0);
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

    /* Footer: reply, boost and favorite (actions with their counters), a
     * link to the post and "Translate" when it makes sense. All in one
     * label: fewer widgets per post. */
    {
        Footer *f = g_new0(Footer, 1);
        char *plain = html_to_text(s->content);

        f->id = g_strdup(s->id);
        f->url = g_strdup(s->url);
        f->acct = g_strdup(s->acct);
        f->visibility = g_strdup(s->visibility);
        f->spoiler = g_strdup(s->spoiler);
        f->mentions = reply_mentions(s);
        f->excerpt = g_utf8_substring(plain, 0, MIN(g_utf8_strlen(plain, -1), 90));
        g_strdelimit(f->excerpt, "\n", ' ');
        f->replies = s->replies;
        f->reblogs = s->reblogs;
        f->favs = s->favourites;
        f->quotes = s->quotes;
        f->quote_policy = g_strdup(s->quote_policy);
        f->favourited = s->favourited;
        f->reblogged = s->reblogged;
        f->translatable = content_label && can_translate(s);
        f->content = content_label;
        g_free(plain);

        w = wrapped_label(post, "", text_width);
        g_object_set_data_full(G_OBJECT(w), "footer", f, footer_free);
        set_footer(w);
        gtk_box_pack_start(GTK_BOX(col), w, FALSE, FALSE, 0);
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
