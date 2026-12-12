/* Elephant - window to write a new post or a reply. */
#ifndef ELEPHANT_COMPOSE_H
#define ELEPHANT_COMPOSE_H

#include <glib.h>

/* Opens the window (or brings it to the front if it is already open). */
void compose_show(void);

/* TRUE while the window is open (the account cannot change then). */
gboolean compose_is_open(void);

/* What a reply needs to know about the post it answers. */
typedef struct {
    const char *id;          /* status being answered */
    const char *acct;        /* its author */
    const char *mentions;    /* "@a @b " to put in the text (author first) */
    const char *visibility;  /* public, unlisted, private, direct */
    const char *spoiler;     /* content warning to keep, or NULL */
    const char *excerpt;     /* beginning of its text, shown on top */
    gboolean manual;         /* quote: the author approves it by hand */
} ComposeReply;

void compose_reply(const ComposeReply *r);

/* Quote a post: a new post that shows it below (Mastodon 4.5+). Uses id,
 * acct, excerpt and manual of the struct. */
void compose_quote(const ComposeReply *r);

/* A new post that starts with @acct; direct: a private mention. */
void compose_mention(const char *acct, gboolean direct);

#endif
