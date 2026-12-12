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
    char *in_reply_to_id;
    gboolean sensitive;
    gboolean has_poll;
    int replies, reblogs, favourites;
    gboolean favourited, reblogged;   /* by the logged-in account */
    GPtrArray *mentions;              /* acct of each mentioned account */
    GPtrArray *mention_ids;           /* their account ids, same order */
    GPtrArray *mention_urls;          /* their profile pages, same order */
    int quotes;                       /* quotes_count (Mastodon 4.5+) */
    char *quote_policy;               /* quote_approval.current_user: automatic,
                                         manual, denied, unknown; NULL if the
                                         server does not have quotes */

    char *acct;          /* author */
    char *display_name;
    char *avatar;
    char *account_id;    /* author's id on our server */
    char *account_url;   /* author's profile page */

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

/* An account (profile). */
typedef struct {
    char *id, *acct, *display_name, *avatar, *header, *url, *note;
    char *created_at;
    int followers, following, statuses;
    gboolean locked, bot;
    GPtrArray *fields;   /* "name\tvalue (HTML)" */
} ApiAccount;

ApiAccount *api_parse_account(const char *json);
GPtrArray  *api_parse_accounts(const char *json);   /* ApiAccount*, never NULL */
void        api_account_free(ApiAccount *a);

/* GET /api/v1/accounts/relationships: does the logged-in account follow
 * this one (or has asked to)? */
typedef struct {
    gboolean following, requested, followed_by, muting, blocking;
} ApiRelationship;
gboolean api_parse_relationship(const char *json, ApiRelationship *r);

/* GET /api/v1/tags/:name: is it followed, and how much it was used in
 * the last 7 days (posts and people). */
gboolean api_parse_tag(const char *json, gboolean *following, int *uses, int *people);

/* GET /api/v2/search with resolve=true for one URL: the first post or
 * account found. Returns TRUE and sets one of *status_id / *account_id. */
gboolean api_parse_search_hit(const char *json, char **status_id, char **account_id);

/* GET /api/v1/statuses/:id/context: ancestors and descendants. */
gboolean api_parse_context(const char *json, GPtrArray **ancestors, GPtrArray **descendants);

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
/* configuration.urls.streaming of /api/v2/instance, as an https:// or
 * http:// base URL; NULL if absent. */
char *api_streaming_url(const char *instance_json);

char *api_get_string(const char *json, const char *key);

/* Human-readable error for a failed response; uses {"error": ...} when
 * the server sent one. */
char *api_error_message(const NetResp *r);

#endif
