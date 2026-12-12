/* Elephant - user settings (~/.config/elephant/elephant.ini) and helpers
 * to open links and media with external programs. */
#ifndef ELEPHANT_CONFIG_H
#define ELEPHANT_CONFIG_H

#include <glib.h>

typedef enum {
    THUMBS_ALWAYS,   /* download thumbnails with the post */
    THUMBS_CLICK,    /* show a button; download when clicked */
    THUMBS_NEVER     /* only links to the pictures */
} ThumbMode;

typedef struct {
    char *browser;          /* command that opens web links */
    char *post_font;        /* font of the posts ("DejaVu Sans Mono 10"), "" = the system's */
    char *media_player;     /* command that plays video/audio URLs */
    int   focus_seconds;    /* refresh while the window is in front, 0 = off */
    int   idle_minutes;     /* refresh while it is in the background, 0 = off */
    gboolean live;          /* streaming: new posts arrive by themselves */
    int   max_posts;        /* posts kept in memory, per column */
    char **columns;         /* visible columns: home, notifications, local,
                               federated, explore */
    char *theme;            /* system, light, dark */
    char *view;             /* classic, styled */
    ThumbMode thumbnails;
    gboolean expand_cw;      /* open content warnings by default */
    gboolean show_sensitive; /* show sensitive media without a click */
} Config;

extern Config config;

void config_load(void);
/* Writes every setting back, keeping the comments of the file. */
void config_save(void);

gboolean config_has_column(const char *id);
/* Shows or hides a column and saves the choice. */
void config_set_column(const char *id, gboolean visible);

/* Replaces a string setting (frees the old value). */
void config_set_str(char **slot, const char *value);

const char *config_thumbs_name(ThumbMode m);

/* Runs `command URI` in the background. */
gboolean config_spawn(const char *command, const char *uri, GError **err);

#endif
