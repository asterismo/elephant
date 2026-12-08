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
    {
        json_object *ms = get_obj(o, "mentions", json_type_array);
        size_t i, n = ms ? json_object_array_length(ms) : 0;
        for (i = 0; i < n; i++) {
            char *a = dup_str(json_object_array_get_idx(ms, i), "acct");
            if (a)
                g_ptr_array_add(s->mentions, a);
        }
    }

    acc = get_obj(o, "account", json_type_object);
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
    g_free(s->acct);
    g_free(s->display_name);
    g_free(s->avatar);
    g_free(s->notif_type);
    if (s->media)
        g_ptr_array_unref(s->media);
    if (s->mentions)
        g_ptr_array_unref(s->mentions);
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
