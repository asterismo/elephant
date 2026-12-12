/* Elephant - a window to browse inside the app: profiles, threads and
 * lists of accounts (who favorited or boosted a post, followers...). */
#ifndef ELEPHANT_BROWSE_H
#define ELEPHANT_BROWSE_H

#include <glib.h>

/* A list of accounts from an API path, e.g. /api/v1/statuses/1/favourited_by */
void browse_people(const char *title, const char *api_path);

/* A profile by its id on our server. */
void browse_profile(const char *account_id);

/* A post with its whole conversation, by its id on our server. */
void browse_thread(const char *status_id);

/* The posts of a hashtag (without the #), with a button to follow it. */
void browse_tag(const char *tag);

/* A link to a post or a profile, maybe on another server: our server is
 * asked to find it (search with resolve). If it cannot, it opens in the
 * browser. */
void browse_url(const char *url);

/* The account changed or logged out: the window closes, its ids belong to
 * the other server. */
void browse_close(void);

#endif
