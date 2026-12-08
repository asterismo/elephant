/* Elephant - Mastodon API objects parsed with json-c. */
#ifndef ELEPHANT_API_H
#define ELEPHANT_API_H

#include <glib.h>
#include "net.h"

typedef struct {
    char *type;          /* image, gifv, video, audio, unknown */
    char *url;
    char *preview_url;
    char *remote_url;
    char *description;   /* alt text */
} Media;

typedef struct Status Status;
struct Status {
    char *id;
    char *created_at;
    char *url;           /* web page of the post */
    char *content;       /* sanitized HTML */
    char *spoiler;       /* content warning text */
    char *language;      /* ISO 639-1 code given by the author, may be NULL */
    char *visibility;    /* public, unlisted, private, direct */
    gboolean sensitive;
    gboolean has_poll;
    int replies, reblogs, favourites;

    char *acct;          /* author */
    char *display_name;
    char *avatar;

    GPtrArray *media;    /* Media* */
    Status *reblog;      /* boosted post, the outer one is the boost */

    /* Notifications are stored as a Status too: the author is who did it,
     * notif_type says what (favourite, reblog, follow...) and reblog holds
     * the post it is about, if any. */
    char *notif_type;
};

/* Parses a JSON array of statuses. Returns NULL and sets *err on failure. */
GPtrArray *api_parse_statuses(const char *json, char **err);
void status_free(Status *s);

/* Parses a JSON array of notifications (GET /api/v1/notifications). */
GPtrArray *api_parse_notifications(const char *json, char **err);

/* Reads a string member of a JSON object body ({"key": "..."}). */
char *api_get_string(const char *json, const char *key);

/* Human-readable error for a failed response; uses {"error": ...} when
 * the server sent one. */
char *api_error_message(const NetResp *r);

#endif
