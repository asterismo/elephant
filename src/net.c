/* Elephant - network layer
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Every request runs in a GThreadPool worker with its own curl easy handle.
 * Workers never touch GTK: they hand the result back with g_idle_add().
 * API calls and images use separate pools so a slow image never delays
 * the timeline.
 */
#include "common.h"
#include "net.h"

#include <curl/curl.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define CACHE_MAX_AGE_DAYS 7

typedef enum { JOB_API, JOB_IMAGE, JOB_UPLOAD } JobKind;

typedef struct {
    JobKind kind;
    char *method, *url, *token, *form;
    char *path, *description;          /* uploads */
    void *mime;                        /* curl_mime of an upload */
    int max_w, max_h;
    NetCallback cb;
    NetPixbufCallback pcb;
    gpointer data;
    NetResp *resp;
    GdkPixbuf *pixbuf;
    /* for net_request_sync() */
    gboolean *done;
    NetResp **out;
} Job;

static GThreadPool *api_pool;
static GThreadPool *img_pool;
static char *img_cache_dir;

/* ---------------------------------------------------------------- curl */

static size_t write_mem(void *ptr, size_t size, size_t n, void *ud)
{
    g_string_append_len((GString *)ud, ptr, (gssize)(size * n));
    return size * n;
}

static size_t write_file(void *ptr, size_t size, size_t n, void *ud)
{
    return fwrite(ptr, size, n, (FILE *)ud) * size;
}

static size_t header_cb(char *buf, size_t size, size_t n, void *ud)
{
    NetResp *r = ud;
    size_t len = size * n;

    if (len > 5 && g_ascii_strncasecmp(buf, "link:", 5) == 0) {
        g_free(r->link);
        r->link = g_strstrip(g_strndup(buf + 5, len - 5));
    }
    return len;
}

static CURL *new_handle(const char *url, long timeout)
{
    CURL *c = curl_easy_init();

    if (!c)
        return NULL;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_USERAGENT, ELEPHANT_UA);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);          /* required in threads */
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, timeout);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");   /* gzip saves bandwidth */
    return c;
}

static NetResp *perform_api(Job *j)
{
    NetResp *r = g_new0(NetResp, 1);
    GString *body = g_string_new(NULL);
    struct curl_slist *hdr = NULL;
    CURL *c = new_handle(j->url, 60L);
    CURLcode rc;

    if (!c) {
        r->error = g_strdup(_("Could not start a network request"));
        r->body = g_string_free(body, FALSE);
        return r;
    }
    if (j->token) {
        char *a = g_strdup_printf("Authorization: Bearer %s", j->token);
        hdr = curl_slist_append(hdr, a);
        g_free(a);
    }
    hdr = curl_slist_append(hdr, "Accept: application/json");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);

    if (j->kind == JOB_UPLOAD) {
        /* multipart/form-data: the file and its description */
        curl_mime *mime = curl_mime_init(c);
        curl_mimepart *part = curl_mime_addpart(mime);
        curl_mime_name(part, "file");
        curl_mime_filedata(part, j->path);
        if (j->description && *j->description) {
            part = curl_mime_addpart(mime);
            curl_mime_name(part, "description");
            curl_mime_data(part, j->description, CURL_ZERO_TERMINATED);
        }
        curl_easy_setopt(c, CURLOPT_MIMEPOST, mime);
        curl_easy_setopt(c, CURLOPT_TIMEOUT, 600L);   /* videos take time */
        j->mime = mime;
    } else if (strcmp(j->method, "POST") == 0)
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, j->form ? j->form : "");
    else if (strcmp(j->method, "GET") != 0) {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, j->method);
        if (j->form)
            curl_easy_setopt(c, CURLOPT_POSTFIELDS, j->form);
    }

    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_mem);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, body);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, header_cb);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, r);

    rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r->status);
    if (rc != CURLE_OK)
        r->error = g_strdup(curl_easy_strerror(rc));
    else if (r->status < 200 || r->status >= 300)
        r->error = g_strdup_printf(_("The server answered with error %ld"), r->status);

    r->len = body->len;
    r->body = g_string_free(body, FALSE);
    if (j->mime) {
        curl_mime_free(j->mime);
        j->mime = NULL;
    }
    curl_slist_free_all(hdr);
    curl_easy_cleanup(c);
    return r;
}

/* Downloads url into path (atomically, via a temporary file). */
static gboolean download_to(const char *url, const char *path)
{
    char *tmp = g_strdup_printf("%s.%p.part", path, (void *)g_thread_self());
    FILE *f = g_fopen(tmp, "wb");
    CURL *c;
    long status = 0;
    CURLcode rc;
    gboolean ok;

    if (!f) {
        g_free(tmp);
        return FALSE;
    }
    c = new_handle(url, 120L);
    if (!c) {
        fclose(f);
        g_unlink(tmp);
        g_free(tmp);
        return FALSE;
    }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_file);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
    rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(c);
    ok = (fclose(f) == 0) && rc == CURLE_OK && status >= 200 && status < 300;
    if (ok)
        ok = g_rename(tmp, path) == 0;
    if (!ok)
        g_unlink(tmp);
    g_free(tmp);
    return ok;
}

static GdkPixbuf *load_image(Job *j)
{
    char *key = g_compute_checksum_for_string(G_CHECKSUM_SHA1, j->url, -1);
    char *path = g_build_filename(img_cache_dir, key, NULL);
    GdkPixbuf *pb = NULL;

    if (g_file_test(path, G_FILE_TEST_EXISTS) || download_to(j->url, path)) {
        if (j->max_w > 0 && j->max_h > 0) {
            int w = 0, h = 0;
            /* Never scale small pictures up: only shrink. */
            if (gdk_pixbuf_get_file_info(path, &w, &h) && w > 0 && h > 0 &&
                w <= j->max_w && h <= j->max_h)
                pb = gdk_pixbuf_new_from_file(path, NULL);
            else
                pb = gdk_pixbuf_new_from_file_at_scale(path, j->max_w, j->max_h,
                                                       TRUE, NULL);
        } else {
            pb = gdk_pixbuf_new_from_file(path, NULL);
        }
        /* A file gdk-pixbuf cannot decode is useless in the cache. */
        if (!pb)
            g_unlink(path);
    }
    g_free(path);
    g_free(key);
    return pb;
}

/* ------------------------------------------------------------- delivery */

static void job_free(Job *j)
{
    g_free(j->method);
    g_free(j->url);
    g_free(j->token);
    g_free(j->form);
    g_free(j->path);
    g_free(j->description);
    g_free(j);
}

static gboolean deliver(gpointer p)
{
    Job *j = p;

    if (j->kind == JOB_API || j->kind == JOB_UPLOAD) {
        if (j->out) {
            *j->out = j->resp;
            *j->done = TRUE;
        } else {
            if (j->cb)
                j->cb(j->resp, j->data);
            net_resp_free(j->resp);
        }
    } else {
        if (j->pcb)
            j->pcb(j->pixbuf, j->data);
        if (j->pixbuf)
            g_object_unref(j->pixbuf);
    }
    job_free(j);
    return FALSE;
}

static void api_worker(gpointer data, gpointer ud)
{
    Job *j = data;
    (void)ud;
    j->resp = perform_api(j);
    g_idle_add(deliver, j);
}

static void img_worker(gpointer data, gpointer ud)
{
    Job *j = data;
    (void)ud;
    j->pixbuf = load_image(j);
    g_idle_add(deliver, j);
}

/* Deletes cached images older than CACHE_MAX_AGE_DAYS, in the background. */
static gpointer prune_cache(gpointer data)
{
    char *dirpath = data;
    GDir *dir = g_dir_open(dirpath, 0, NULL);
    const char *name;
    time_t limit = time(NULL) - (time_t)CACHE_MAX_AGE_DAYS * 86400;

    if (dir) {
        while ((name = g_dir_read_name(dir))) {
            char *p = g_build_filename(dirpath, name, NULL);
            GStatBuf st;
            if (g_stat(p, &st) == 0 && st.st_mtime < limit)
                g_unlink(p);
            g_free(p);
        }
        g_dir_close(dir);
    }
    g_free(dirpath);
    return NULL;
}

/* ------------------------------------------------------------ public API */

void net_init(void)
{
    GThread *t;

    curl_global_init(CURL_GLOBAL_DEFAULT);
    img_cache_dir = g_build_filename(g_get_user_cache_dir(), "elephant", "img", NULL);
    g_mkdir_with_parents(img_cache_dir, 0700);

    api_pool = g_thread_pool_new(api_worker, NULL, 2, FALSE, NULL);
    img_pool = g_thread_pool_new(img_worker, NULL, 3, FALSE, NULL);

    t = g_thread_new("cache-prune", prune_cache, g_strdup(img_cache_dir));
    g_thread_unref(t);
}

static Job *api_job(const char *method, const char *url, const char *token,
                    const char *form)
{
    Job *j = g_new0(Job, 1);
    j->kind = JOB_API;
    j->method = g_strdup(method);
    j->url = g_strdup(url);
    j->token = g_strdup(token);
    j->form = g_strdup(form);
    return j;
}

void net_request(const char *method, const char *url, const char *token,
                 const char *form, NetCallback cb, gpointer data)
{
    Job *j = api_job(method, url, token, form);
    j->cb = cb;
    j->data = data;
    g_thread_pool_push(api_pool, j, NULL);
}

NetResp *net_request_sync(const char *method, const char *url,
                          const char *token, const char *form)
{
    gboolean done = FALSE;
    NetResp *resp = NULL;
    Job *j = api_job(method, url, token, form);

    j->done = &done;
    j->out = &resp;
    g_thread_pool_push(api_pool, j, NULL);
    while (!done)
        g_main_context_iteration(NULL, TRUE);
    return resp;
}

NetResp *net_upload_sync(const char *url, const char *token,
                         const char *path, const char *description)
{
    gboolean done = FALSE;
    NetResp *resp = NULL;
    Job *j = api_job("POST", url, token, NULL);

    j->kind = JOB_UPLOAD;
    j->path = g_strdup(path);
    j->description = g_strdup(description);
    j->done = &done;
    j->out = &resp;
    g_thread_pool_push(api_pool, j, NULL);
    while (!done)
        g_main_context_iteration(NULL, TRUE);
    return resp;
}

void net_image(const char *url, int max_w, int max_h,
               NetPixbufCallback cb, gpointer data)
{
    Job *j;

    if (!url || !*url) {
        cb(NULL, data);
        return;
    }
    j = g_new0(Job, 1);
    j->kind = JOB_IMAGE;
    j->url = g_strdup(url);
    j->max_w = max_w;
    j->max_h = max_h;
    j->pcb = cb;
    j->data = data;
    g_thread_pool_push(img_pool, j, NULL);
}

void net_resp_free(NetResp *r)
{
    if (!r)
        return;
    g_free(r->body);
    g_free(r->link);
    g_free(r->error);
    g_free(r);
}

void net_form_add(GString *form, const char *key, const char *value)
{
    char *v = g_uri_escape_string(value ? value : "", NULL, FALSE);
    if (form->len)
        g_string_append_c(form, '&');
    g_string_append_printf(form, "%s=%s", key, v);
    g_free(v);
}

/* ------------------------------------------------------------- streaming */

/* A long-lived Server-Sent Events connection (Mastodon's streaming API).
 * One thread per stream reads the events and hands each one to the main
 * thread. On errors it reconnects by itself, waiting a little longer each
 * time. Mastodon sends a heartbeat every ~15 s, so a connection that stays
 * silent for a minute is taken as dead. */
struct _NetStream {
    gint refs;
    gint stop;                       /* atomic: set by net_stream_close */
    gboolean closed;                 /* main thread only */
    char *url, *token;
    NetStreamEvent on_event;
    NetStreamState on_state;
    gpointer data;
    /* thread side */
    GString *line, *event, *payload;
    gboolean connected;
    CURL *curl;
};

typedef struct {
    NetStream *s;
    char *event, *payload;           /* NULL event: a state change */
    gboolean connected;
} StreamMsg;

static void stream_unref(NetStream *s)
{
    if (!g_atomic_int_dec_and_test(&s->refs))
        return;
    g_free(s->url);
    if (s->token) {
        memset(s->token, 0, strlen(s->token));
        g_free(s->token);
    }
    g_free(s);
}

static gboolean stream_deliver(gpointer p)
{
    StreamMsg *m = p;

    if (!m->s->closed) {
        if (m->event)
            m->s->on_event(m->event, m->payload, m->s->data);
        else if (m->s->on_state)
            m->s->on_state(m->connected, m->s->data);
    }
    stream_unref(m->s);
    g_free(m->event);
    g_free(m->payload);
    g_free(m);
    return FALSE;
}

static void stream_post(NetStream *s, const char *event, const char *payload, gboolean connected)
{
    StreamMsg *m = g_new0(StreamMsg, 1);
    g_atomic_int_inc(&s->refs);
    m->s = s;
    m->event = g_strdup(event);
    m->payload = g_strdup(payload);
    m->connected = connected;
    g_idle_add(stream_deliver, m);
}

/* One line of the event stream (without its newline). */
static void stream_line(NetStream *s, const char *l)
{
    if (*l == '\0') {                       /* blank line: dispatch */
        if (s->event->len && s->payload->len)
            stream_post(s, s->event->str, s->payload->str, FALSE);
        g_string_truncate(s->event, 0);
        g_string_truncate(s->payload, 0);
    } else if (*l == ':') {
        /* comment or heartbeat */
    } else if (g_str_has_prefix(l, "event:")) {
        g_string_assign(s->event, g_strstrip((char *)l + 6));
    } else if (g_str_has_prefix(l, "data:")) {
        const char *d = l + 5;
        if (*d == ' ')
            d++;
        if (s->payload->len)
            g_string_append_c(s->payload, '\n');
        g_string_append(s->payload, d);
    }
}

static size_t stream_write(void *ptr, size_t size, size_t n, void *ud)
{
    NetStream *s = ud;
    const char *p = ptr;
    size_t len = size * n, i;
    long code = 0;

    if (g_atomic_int_get(&s->stop))
        return 0;
    if (!s->connected) {
        curl_easy_getinfo(s->curl, CURLINFO_RESPONSE_CODE, &code);
        if (code != 200)
            return 0;                       /* an error page, not a stream */
        s->connected = TRUE;
        stream_post(s, NULL, NULL, TRUE);
    }
    for (i = 0; i < len; i++) {
        if (p[i] == '\n') {
            if (s->line->len && s->line->str[s->line->len - 1] == '\r')
                g_string_truncate(s->line, s->line->len - 1);
            stream_line(s, s->line->str);
            g_string_truncate(s->line, 0);
        } else if (s->line->len < 4 * 1024 * 1024) {
            g_string_append_c(s->line, p[i]);
        }
    }
    return len;
}

static int stream_progress(void *ud, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    NetStream *s = ud;
    (void)a; (void)b; (void)c; (void)d;
    return g_atomic_int_get(&s->stop) ? 1 : 0;
}

static gpointer stream_thread(gpointer data)
{
    NetStream *s = data;
    int wait = 2;

    s->line = g_string_new(NULL);
    s->event = g_string_new(NULL);
    s->payload = g_string_new(NULL);
    while (!g_atomic_int_get(&s->stop)) {
        struct curl_slist *hdr = NULL;
        CURL *c = new_handle(s->url, 0L);
        int i;

        if (c) {
            char *a = s->token ? g_strdup_printf("Authorization: Bearer %s", s->token) : NULL;
            if (a)
                hdr = curl_slist_append(hdr, a);
            g_free(a);
            hdr = curl_slist_append(hdr, "Accept: text/event-stream");
            curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);
            curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, NULL);   /* no buffering by gzip */
            curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, stream_write);
            curl_easy_setopt(c, CURLOPT_WRITEDATA, s);
            curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, stream_progress);
            curl_easy_setopt(c, CURLOPT_XFERINFODATA, s);
            curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
            curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
            s->curl = c;
            s->connected = FALSE;
            g_string_truncate(s->line, 0);
            g_string_truncate(s->event, 0);
            g_string_truncate(s->payload, 0);
            curl_easy_perform(c);
            if (s->connected) {
                wait = 2;                   /* it worked for a while */
                stream_post(s, NULL, NULL, FALSE);
            }
            s->curl = NULL;
            curl_easy_cleanup(c);
            curl_slist_free_all(hdr);
        }
        /* wait before reconnecting, checking for a stop twice a second */
        for (i = 0; i < wait * 2 && !g_atomic_int_get(&s->stop); i++)
            g_usleep(G_USEC_PER_SEC / 2);
        wait = MIN(wait * 2, 120);
    }
    g_string_free(s->line, TRUE);
    g_string_free(s->event, TRUE);
    g_string_free(s->payload, TRUE);
    stream_unref(s);
    return NULL;
}

NetStream *net_stream_open(const char *url, const char *token,
                           NetStreamEvent on_event, NetStreamState on_state,
                           gpointer data)
{
    NetStream *s = g_new0(NetStream, 1);
    GThread *t;

    s->refs = 2;                     /* the caller and the thread */
    s->url = g_strdup(url);
    s->token = g_strdup(token);
    s->on_event = on_event;
    s->on_state = on_state;
    s->data = data;
    t = g_thread_new("stream", stream_thread, s);
    g_thread_unref(t);
    return s;
}

void net_stream_close(NetStream *s)
{
    if (!s)
        return;
    s->closed = TRUE;                /* no callback runs after this */
    g_atomic_int_set(&s->stop, 1);
    stream_unref(s);
}
