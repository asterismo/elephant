/* Elephant - one column of the deck: a scrolling list of posts. */
#ifndef ELEPHANT_TIMELINE_H
#define ELEPHANT_TIMELINE_H

#include <gtk/gtk.h>
#include "account.h"

typedef enum {
    TIMELINE_STATUSES,       /* home, local, federated: paged with max_id/min_id */
    TIMELINE_NOTIFICATIONS,  /* same paging, notification objects */
    TIMELINE_TRENDS          /* trending posts: paged with offset, refresh reloads */
} TimelineKind;

typedef struct _Timeline Timeline;

/* path: API path, may carry a query, e.g. "/api/v1/timelines/public?local=true" */
Timeline  *timeline_new(const char *title, const char *path, TimelineKind kind);
GtkWidget *timeline_widget(Timeline *t);   /* the column, with its header */

/* The timeline does not own the account. NULL empties the column and
 * frees its posts. */
void timeline_set_account(Timeline *t, Account *a);
void timeline_refresh(Timeline *t);
void timeline_load_more(Timeline *t);
void timeline_scroll_top(Timeline *t);

#endif
