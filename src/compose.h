/* Elephant - window to write a new post or a reply. */
#ifndef ELEPHANT_COMPOSE_H
#define ELEPHANT_COMPOSE_H

/* Opens the window (or brings it to the front if it is already open). */
void compose_show(void);

/* What a reply needs to know about the post it answers. */
typedef struct {
    const char *id;          /* status being answered */
    const char *acct;        /* its author */
    const char *mentions;    /* "@a @b " to put in the text (author first) */
    const char *visibility;  /* public, unlisted, private, direct */
    const char *spoiler;     /* content warning to keep, or NULL */
    const char *excerpt;     /* beginning of its text, shown on top */
} ComposeReply;

void compose_reply(const ComposeReply *r);

#endif
