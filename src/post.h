/* Elephant - the widget that shows one post. */
#ifndef ELEPHANT_POST_H
#define ELEPHANT_POST_H

#include <gtk/gtk.h>
#include "api.h"

#define POST_AVATAR_SIZE 48

/* text_width: width in pixels for the wrapped text. */
GtkWidget  *post_new(const Status *st, int text_width);
void        post_set_width(GtkWidget *post, int text_width);
const char *post_get_id(GtkWidget *post);

/* An avatar image of size x size (from the shared cache). */
GtkWidget  *post_avatar(const char *url, int size);

/* Opens a link from a post or a profile: mentions and links to posts or
 * profiles on other servers open inside Elephant when possible, the rest
 * in the browser. from: the label, to find the post it belongs to. */
void        post_open_link(GtkWidget *from, const char *uri);

/* Connects a label's links to post_open_link() (and the footer actions). */
void        post_connect_links(GtkWidget *label);

#endif
