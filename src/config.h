/* Elephant - user settings (~/.config/elephant/elephant.ini) and helpers
 * to open links and media with external programs. */
#ifndef ELEPHANT_CONFIG_H
#define ELEPHANT_CONFIG_H

#include <glib.h>

typedef struct {
    char *browser;         /* command that opens web links */
    char *media_player;    /* command that plays video/audio URLs */
    int   refresh_minutes; /* automatic refresh, 0 = off */
    int   max_posts;       /* posts kept in memory, per column */
    char **columns;        /* visible columns: home, notifications, local,
                              federated, explore */
} Config;

extern Config config;

void config_load(void);

gboolean config_has_column(const char *id);
/* Shows or hides a column and saves the choice in elephant.ini. */
void config_set_column(const char *id, gboolean visible);

/* Runs `command URI` in the background. */
gboolean config_spawn(const char *command, const char *uri, GError **err);

#endif
