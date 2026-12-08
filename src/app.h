/* Elephant - things of the main window other modules need. */
#ifndef ELEPHANT_APP_H
#define ELEPHANT_APP_H

#include <gtk/gtk.h>

GtkWindow *app_window(void);

/* Shows a message in the status bar. */
void app_status(const char *fmt, ...) G_GNUC_PRINTF(1, 2);

/* Opens a web link with the configured browser. */
void app_open_link(const char *uri);

/* Plays a video/audio URL with the configured media player. */
void app_play_media(const char *uri);

#endif
