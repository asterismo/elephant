/* Elephant - Mastodon API objects
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Only the fields Elephant shows are copied out of the JSON tree, which
 * is freed right away: a parsed timeline costs a few KB, not the whole
 * response.
 */
#include "common.h"
#include "api.h"

#include <json-c/json.h>
#include <stdlib.h>
#include <string.h>

static char *dup_str(json_object *o, const char *key)
{
    json_object *v;
    if (o && json_object_object_get_ex(o, key, &v) &&
        json_object_is_type(v, json_type_string))
        return g_strdup(json_object_get_string(v));
    return NULL;
}

static int get_int(json_object *o, const char *key)
{
    json_object *v;
    if (o && json_object_object_get_ex(o, key, &v) &&
        json_object_is_type(v, json_type_int))
        return json_object_get_int(v);
    return 0;
}

static gboolean get_bool(json_object *o, const char *key)
{
    json_object *v;
    if (o && json_object_object_get_ex(o, key, &v) &&
        json_object_is_type(v, json_type_boolean))
        return json_object_get_boolean(v);
    return FALSE;
}

static json_object *get_obj(json_object *o, const char *key, json_type type)
{
    json_object *v;
    if (o && json_object_object_get_ex(o, key, &v) && json_object_is_type(v, type))
        return v;
    return NULL;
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

static Status *parse_status(json_object *o)
{
    Status *s = g_new0(Status, 1);
    json_object *acc, *media, *reblog;

    s->id = dup_str(o, "id");
    s->created_at = dup_str(o, "created_at");
    s->url = dup_str(o, "url");
    if (!s->url)
        s->url = dup_str(o, "uri");
    s->content = dup_str(o, "content");
    s->spoiler = dup_str(o, "spoiler_text");
    s->language = dup_str(o, "language");
    s->visibility = dup_str(o, "visibility");
    s->in_reply_to_id = dup_str(o, "in_reply_to_id");
    s->sensitive = get_bool(o, "sensitive");
    s->has_poll = get_obj(o, "poll", json_type_object) != NULL;
    s->replies = get_int(o, "replies_count");
    s->reblogs = get_int(o, "reblogs_count");
    s->favourites = get_int(o, "favourites_count");
    s->favourited = get_bool(o, "favourited");
    s->reblogged = get_bool(o, "reblogged");
    s->quotes = get_int(o, "quotes_count");
    s->quote_policy = dup_str(get_obj(o, "quote_approval", json_type_object), "current_user");
    s->mentions = g_ptr_array_new_with_free_func(g_free);
    s->mention_ids = g_ptr_array_new_with_free_func(g_free);
    s->mention_urls = g_ptr_array_new_with_free_func(g_free);
    {
        json_object *ms = get_obj(o, "mentions", json_type_array);
        size_t i, n = ms ? json_object_array_length(ms) : 0;
        for (i = 0; i < n; i++) {
            json_object *mo = json_object_array_get_idx(ms, i);
            char *a = dup_str(mo, "acct");
            if (!a)
                continue;
            g_ptr_array_add(s->mentions, a);
            g_ptr_array_add(s->mention_ids, dup_str(mo, "id"));
            g_ptr_array_add(s->mention_urls, dup_str(mo, "url"));
        }
    }

    acc = get_obj(o, "account", json_type_object);
    s->account_id = dup_str(acc, "id");
    s->account_url = dup_str(acc, "url");
    s->acct = dup_str(acc, "acct");
    s->display_name = dup_str(acc, "display_name");
    /* The static avatar avoids decoding animated GIFs on every post. */
    s->avatar = dup_str(acc, "avatar_static");
    if (!s->avatar)
        s->avatar = dup_str(acc, "avatar");

    s->media = g_ptr_array_new_with_free_func(media_free);
    media = get_obj(o, "media_attachments", json_type_array);
    if (media) {
        size_t i, n = json_object_array_length(media);
        for (i = 0; i < n; i++) {
            json_object *mo = json_object_array_get_idx(media, i);
            Media *m;
            if (!json_object_is_type(mo, json_type_object))
                continue;
            m = g_new0(Media, 1);
            m->type = dup_str(mo, "type");
            m->url = dup_str(mo, "url");
            m->preview_url = dup_str(mo, "preview_url");
            m->remote_url = dup_str(mo, "remote_url");
            m->description = dup_str(mo, "description");
            if (!m->type)
                m->type = g_strdup("unknown");
            /* Remote media the server has not cached yet has no url. */
            if (!m->url && m->remote_url)
                m->url = g_strdup(m->remote_url);
            g_ptr_array_add(s->media, m);
        }
    }

    reblog = get_obj(o, "reblog", json_type_object);
    if (reblog)
        s->reblog = parse_status(reblog);
    return s;
}

void status_free(Status *s)
{
    if (!s)
        return;
    g_free(s->id);
    g_free(s->created_at);
    g_free(s->url);
    g_free(s->content);
    g_free(s->spoiler);
    g_free(s->language);
    g_free(s->visibility);
    g_free(s->in_reply_to_id);
    g_free(s->acct);
    g_free(s->display_name);
    g_free(s->avatar);
    g_free(s->notif_type);
    if (s->media)
        g_ptr_array_unref(s->media);
    if (s->mentions)
        g_ptr_array_unref(s->mentions);
    if (s->mention_ids)
        g_ptr_array_unref(s->mention_ids);
    if (s->mention_urls)
        g_ptr_array_unref(s->mention_urls);
    g_free(s->account_id);
    g_free(s->account_url);
    g_free(s->quote_policy);
    status_free(s->reblog);
    g_free(s);
}

GPtrArray *api_parse_statuses(const char *json, char **err)
{
    json_object *root = json ? json_tokener_parse(json) : NULL;
    GPtrArray *arr;
    size_t i, n;

    if (!root || !json_object_is_type(root, json_type_array)) {
        if (err)
            *err = g_strdup(_("The server sent an unexpected answer"));
        if (root)
            json_object_put(root);
        return NULL;
    }
    n = json_object_array_length(root);
    arr = g_ptr_array_new_with_free_func((GDestroyNotify)status_free);
    for (i = 0; i < n; i++) {
        json_object *o = json_object_array_get_idx(root, i);
        if (json_object_is_type(o, json_type_object))
            g_ptr_array_add(arr, parse_status(o));
    }
    json_object_put(root);
    return arr;
}

Status *api_parse_status(const char *json)
{
    json_object *root = json ? json_tokener_parse(json) : NULL;
    Status *s = NULL;

    if (root && json_object_is_type(root, json_type_object))
        s = parse_status(root);
    if (root)
        json_object_put(root);
    return s;
}

GPtrArray *api_parse_notifications(const char *json, char **err)
{
    json_object *root = json ? json_tokener_parse(json) : NULL;
    GPtrArray *arr;
    size_t i, n;

    if (!root || !json_object_is_type(root, json_type_array)) {
        if (err)
            *err = g_strdup(_("The server sent an unexpected answer"));
        if (root)
            json_object_put(root);
        return NULL;
    }
    n = json_object_array_length(root);
    arr = g_ptr_array_new_with_free_func((GDestroyNotify)status_free);
    for (i = 0; i < n; i++) {
        json_object *o = json_object_array_get_idx(root, i);
        json_object *acc, *st;
        Status *s;

        if (!json_object_is_type(o, json_type_object))
            continue;
        s = g_new0(Status, 1);
        s->id = dup_str(o, "id");
        s->notif_type = dup_str(o, "type");
        if (!s->notif_type)
            s->notif_type = g_strdup("unknown");
        s->created_at = dup_str(o, "created_at");
        acc = get_obj(o, "account", json_type_object);
        s->acct = dup_str(acc, "acct");
        s->display_name = dup_str(acc, "display_name");
        s->avatar = dup_str(acc, "avatar_static");
        if (!s->avatar)
            s->avatar = dup_str(acc, "avatar");
        s->url = dup_str(acc, "url");
        s->account_id = dup_str(acc, "id");
        s->account_url = dup_str(acc, "url");
        s->media = g_ptr_array_new();
        st = get_obj(o, "status", json_type_object);
        if (st)
            s->reblog = parse_status(st);
        g_ptr_array_add(arr, s);
    }
    json_object_put(root);
    return arr;
}

static int path_int(json_object *o, const char *a, const char *b, const char *c, int def)
{
    json_object *v = o;
    const char *keys[3];
    int i;

    keys[0] = a; keys[1] = b; keys[2] = c;
    for (i = 0; i < 3 && keys[i]; i++)
        if (!v || !json_object_object_get_ex(v, keys[i], &v))
            return def;
    return v && json_object_is_type(v, json_type_int) ? json_object_get_int(v) : def;
}

void api_parse_instance(const char *json, InstanceLimits *l)
{
    json_object *root = json ? json_tokener_parse(json) : NULL;

    l->max_chars = 500;
    l->max_media = 4;
    l->poll_max_options = 4;
    l->poll_option_chars = 50;
    if (!root)
        return;
    l->max_chars = path_int(root, "configuration", "statuses", "max_characters", l->max_chars);
    /* Pleroma/Akkoma */
    l->max_chars = path_int(root, "max_toot_chars", NULL, NULL, l->max_chars);
    l->max_media = path_int(root, "configuration", "statuses", "max_media_attachments", l->max_media);
    l->poll_max_options = path_int(root, "configuration", "polls", "max_options", l->poll_max_options);
    l->poll_option_chars = path_int(root, "configuration", "polls", "max_characters_per_option",
                                    l->poll_option_chars);
    json_object_put(root);
}

GPtrArray *api_parse_suggestions(const char *json, gboolean hashtags)
{
    json_object *root = json ? json_tokener_parse(json) : NULL;
    json_object *list;
    GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
    size_t i, n;

    if (!root)
        return out;
    list = get_obj(root, hashtags ? "hashtags" : "accounts", json_type_array);
    n = list ? json_object_array_length(list) : 0;
    for (i = 0; i < n; i++) {
        json_object *o = json_object_array_get_idx(list, i);
        if (hashtags) {
            char *name = dup_str(o, "name");
            if (name)
                g_ptr_array_add(out, name);
        } else {
            char *acct = dup_str(o, "acct");
            char *dn = dup_str(o, "display_name");
            if (acct)
                g_ptr_array_add(out, g_strdup_printf("%s\t%s", acct, dn ? dn : ""));
            g_free(acct);
            g_free(dn);
        }
    }
    json_object_put(root);
    return out;
}

static ApiAccount *account_from(json_object *o)
{
    ApiAccount *a;
    json_object *fl;
    size_t i, n;

    if (!o || !json_object_is_type(o, json_type_object))
        return NULL;
    a = g_new0(ApiAccount, 1);
    a->id = dup_str(o, "id");
    a->acct = dup_str(o, "acct");
    a->display_name = dup_str(o, "display_name");
    a->avatar = dup_str(o, "avatar_static");
    if (!a->avatar)
        a->avatar = dup_str(o, "avatar");
    a->header = dup_str(o, "header_static");
    a->url = dup_str(o, "url");
    a->note = dup_str(o, "note");
    a->created_at = dup_str(o, "created_at");
    a->followers = get_int(o, "followers_count");
    a->following = get_int(o, "following_count");
    a->statuses = get_int(o, "statuses_count");
    a->locked = get_bool(o, "locked");
    a->bot = get_bool(o, "bot");
    a->fields = g_ptr_array_new_with_free_func(g_free);
    fl = get_obj(o, "fields", json_type_array);
    n = fl ? json_object_array_length(fl) : 0;
    for (i = 0; i < n; i++) {
        json_object *f = json_object_array_get_idx(fl, i);
        char *name = dup_str(f, "name"), *value = dup_str(f, "value");
        if (name && value)
            g_ptr_array_add(a->fields, g_strdup_printf("%s\t%s", name, value));
        g_free(name);
        g_free(value);
    }
    return a;
}

void api_account_free(ApiAccount *a)
{
    if (!a)
        return;
    g_free(a->id);
    g_free(a->acct);
    g_free(a->display_name);
    g_free(a->avatar);
    g_free(a->header);
    g_free(a->url);
    g_free(a->note);
    g_free(a->created_at);
    if (a->fields)
        g_ptr_array_unref(a->fields);
    g_free(a);
}

ApiAccount *api_parse_account(const char *json)
{
    json_object *root = json ? json_tokener_parse(json) : NULL;
    ApiAccount *a = account_from(root);
    if (root)
        json_object_put(root);
    return a;
}

GPtrArray *api_parse_accounts(const char *json)
{
    json_object *root = json ? json_tokener_parse(json) : NULL;
    GPtrArray *out = g_ptr_array_new_with_free_func((GDestroyNotify)api_account_free);
    size_t i, n;

    if (root && json_object_is_type(root, json_type_array)) {
        n = json_object_array_length(root);
        for (i = 0; i < n; i++) {
            ApiAccount *a = account_from(json_object_array_get_idx(root, i));
            if (a)
                g_ptr_array_add(out, a);
        }
    }
    if (root)
        json_object_put(root);
    return out;
}

gboolean api_parse_relationship(const char *json, ApiRelationship *r)
{
    json_object *root = json ? json_tokener_parse(json) : NULL, *o = root;
    gboolean ok = FALSE;

    memset(r, 0, sizeof *r);
    if (o && json_object_is_type(o, json_type_array))
        o = json_object_array_length(o) ? json_object_array_get_idx(o, 0) : NULL;
    if (o && json_object_is_type(o, json_type_object)) {
        r->following = get_bool(o, "following");
        r->requested = get_bool(o, "requested");
        r->followed_by = get_bool(o, "followed_by");
        r->muting = get_bool(o, "muting");
        r->blocking = get_bool(o, "blocking");
        ok = TRUE;
    }
    if (root)
        json_object_put(root);
    return ok;
}

gboolean api_parse_tag(const char *json, gboolean *following, int *uses, int *people)
{
    json_object *root = json ? json_tokener_parse(json) : NULL, *h;
    size_t i, n;

    *following = FALSE;
    *uses = *people = 0;
    if (!root || !json_object_is_type(root, json_type_object)) {
        if (root)
            json_object_put(root);
        return FALSE;
    }
    *following = get_bool(root, "following");
    h = get_obj(root, "history", json_type_array);
    n = h ? MIN(json_object_array_length(h), 7) : 0;
    for (i = 0; i < n; i++) {
        json_object *d = json_object_array_get_idx(h, i);
        char *u = dup_str(d, "uses"), *a = dup_str(d, "accounts");
        *uses += u ? atoi(u) : get_int(d, "uses");
        *people += a ? atoi(a) : get_int(d, "accounts");
        g_free(u);
        g_free(a);
    }
    json_object_put(root);
    return TRUE;
}

gboolean api_parse_search_hit(const char *json, char **status_id, char **account_id)
{
    json_object *root = json ? json_tokener_parse(json) : NULL, *l;
    gboolean ok = FALSE;

    *status_id = *account_id = NULL;
    if (!root)
        return FALSE;
    l = get_obj(root, "statuses", json_type_array);
    if (l && json_object_array_length(l)) {
        *status_id = dup_str(json_object_array_get_idx(l, 0), "id");
        ok = *status_id != NULL;
    }
    l = get_obj(root, "accounts", json_type_array);
    if (!ok && l && json_object_array_length(l)) {
        *account_id = dup_str(json_object_array_get_idx(l, 0), "id");
        ok = *account_id != NULL;
    }
    json_object_put(root);
    return ok;
}

static GPtrArray *statuses_from(json_object *l)
{
    GPtrArray *arr = g_ptr_array_new_with_free_func((GDestroyNotify)status_free);
    size_t i, n = l ? json_object_array_length(l) : 0;
    for (i = 0; i < n; i++) {
        json_object *o = json_object_array_get_idx(l, i);
        if (json_object_is_type(o, json_type_object))
            g_ptr_array_add(arr, parse_status(o));
    }
    return arr;
}

gboolean api_parse_context(const char *json, GPtrArray **ancestors, GPtrArray **descendants)
{
    json_object *root = json ? json_tokener_parse(json) : NULL;

    if (!root || !json_object_is_type(root, json_type_object)) {
        if (root)
            json_object_put(root);
        return FALSE;
    }
    *ancestors = statuses_from(get_obj(root, "ancestors", json_type_array));
    *descendants = statuses_from(get_obj(root, "descendants", json_type_array));
    json_object_put(root);
    return TRUE;
}

char *api_streaming_url(const char *json)
{
    json_object *root = json_tokener_parse(json), *o;
    char *url = NULL, *out = NULL;

    if (!root)
        return NULL;
    o = get_obj(root, "configuration", json_type_object);
    o = o ? get_obj(o, "urls", json_type_object) : NULL;
    url = o ? dup_str(o, "streaming") : NULL;
    if (!url) {                      /* v1: urls.streaming_api */
        o = get_obj(root, "urls", json_type_object);
        url = o ? dup_str(o, "streaming_api") : NULL;
    }
    json_object_put(root);
    if (url && g_str_has_prefix(url, "wss://"))
        out = g_strconcat("https://", url + 6, NULL);
    else if (url && g_str_has_prefix(url, "ws://"))
        out = g_strconcat("http://", url + 5, NULL);
    else if (url && *url)
        out = g_strdup(url);
    g_free(url);
    while (out && *out && out[strlen(out) - 1] == '/')
        out[strlen(out) - 1] = '\0';
    return out;
}

char *api_get_string(const char *json, const char *key)
{
    json_object *root = json ? json_tokener_parse(json) : NULL;
    char *s = NULL;

    if (root) {
        if (json_object_is_type(root, json_type_object))
            s = dup_str(root, key);
        json_object_put(root);
    }
    return s;
}

char *api_error_message(const NetResp *r)
{
    char *msg;

    if (!r)
        return g_strdup(_("No answer from the server"));
    if (r->status == 0)
        return g_strdup(r->error ? r->error : _("No answer from the server"));
    msg = api_get_string(r->body, "error_description");
    if (!msg)
        msg = api_get_string(r->body, "error");
    if (msg)
        return msg;
    return g_strdup(r->error ? r->error : _("Unknown error"));
}
