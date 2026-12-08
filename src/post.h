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

#endif
