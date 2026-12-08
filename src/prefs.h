/* Elephant - Preferences dialog. */
#ifndef ELEPHANT_PREFS_H
#define ELEPHANT_PREFS_H

#include <gtk/gtk.h>

/* Shows the dialog. Returns TRUE if the user saved changes; the new
 * values are already in `config` and in elephant.ini. */
gboolean prefs_show(GtkWindow *parent);

#endif
