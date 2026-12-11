/* Elephant - network layer: libcurl requests in worker threads.
 * Results are always delivered on the GTK main thread. */
#ifndef ELEPHANT_NET_H
#define ELEPHANT_NET_H

#include <glib.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

typedef struct {
    long   status;   /* HTTP status, 0 if the request never got an answer */
    char  *body;     /* NUL-terminated response body */
    gsize  len;
    char  *link;     /* value of the Link: header, if any */
    char  *error;    /* NULL on success (2xx) */
} NetResp;

/* resp is owned by the network layer and freed after the callback returns. */
typedef void (*NetCallback)(NetResp *resp, gpointer data);
/* pixbuf may be NULL on failure; take a reference if you keep it. */
typedef void (*NetPixbufCallback)(GdkPixbuf *pixbuf, gpointer data);

void net_init(void);

/* method: "GET", "POST" or another verb. form: url-encoded body or NULL. */
void net_request(const char *method, const char *url, const char *token,
                 const char *form, NetCallback cb, gpointer data);

/* Same, but waits for the answer while keeping the GUI alive.
 * Caller frees the result with net_resp_free(). */
NetResp *net_request_sync(const char *method, const char *url,
                          const char *token, const char *form);

/* Uploads a file as multipart/form-data (field "file", plus
 * "description" if given), waiting while keeping the GUI alive. */
NetResp *net_upload_sync(const char *url, const char *token,
                         const char *path, const char *description);

/* Downloads (or reads from the disk cache) an image and decodes it,
 * scaled to fit max_w x max_h, in a worker thread. */
void net_image(const char *url, int max_w, int max_h,
               NetPixbufCallback cb, gpointer data);

void net_resp_free(NetResp *r);

/* A Server-Sent Events connection that stays open (Mastodon streaming).
 * It reconnects by itself. Callbacks run on the main thread: on_event for
 * each event (e.g. "update" with a JSON post), on_state when the
 * connection is made or lost. After net_stream_close() no callback runs. */
typedef struct _NetStream NetStream;
typedef void (*NetStreamEvent)(const char *event, const char *data, gpointer ud);
typedef void (*NetStreamState)(gboolean connected, gpointer ud);
NetStream *net_stream_open(const char *url, const char *token,
                           NetStreamEvent on_event, NetStreamState on_state,
                           gpointer data);
void net_stream_close(NetStream *s);

/* Appends key=value (value URL-escaped) to a form body. */
void net_form_add(GString *form, const char *key, const char *value);

#endif
