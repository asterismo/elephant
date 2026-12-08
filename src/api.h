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
    gboolean favourited, reblogged;   /* by the logged-in account */
    GPtrArray *mentions;              /* acct of each mentioned account */
    int quotes;                       /* quotes_count (Mastodon 4.5+) */
    char *quote_policy;               /* quote_approval.current_user: automatic,
                                         manual, denied, unknown; NULL if the
                                         server does not have quotes */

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

/* Parses one status (the answer of /favourite, /reblog...). */
Status *api_parse_status(const char *json);

/* Parses a JSON array of notifications (GET /api/v1/notifications). */
GPtrArray *api_parse_notifications(const char *json, char **err);

/* Limits of the server for new posts (GET /api/v2/instance). */
typedef struct {
    int max_chars;          /* characters per post (500 on Mastodon) */
    int max_media;          /* attachments per post (4) */
    int poll_max_options;   /* options per poll (4) */
    int poll_option_chars;  /* characters per option (50) */
} InstanceLimits;

/* Fills *l from the /api/v2/instance (or v1) JSON; keeps the defaults
 * for what is missing. */
void api_parse_instance(const char *json, InstanceLimits *l);

/* Suggestions for autocompletion from GET /api/v2/search: each item is
 * "acct\tDisplay name" for accounts, or "tag" for hashtags. */
GPtrArray *api_parse_suggestions(const char *json, gboolean hashtags);

/* Reads a string member of a JSON object body ({"key": "..."}). */
char *api_get_string(const char *json, const char *key);

/* Human-readable error for a failed response; uses {"error": ...} when
 * the server sent one. */
char *api_error_message(const NetResp *r);

#endif
