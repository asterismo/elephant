/* Elephant - settings
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 */
#include "common.h"
#include "config.h"

#include <glib/gstdio.h>
#include <string.h>

Config config;

#define DEFAULT_COLUMNS "home;notifications;local;explore"

static const char *DEFAULT_FILE =
    "# Elephant settings (most of them can also be changed in\n"
    "# Edit > Preferences and in the View menu)\n"
    "[general]\n"
    "# Command used to open web links (the URL is added at the end)\n"
    "browser=xdg-open\n"
    "# Command used to play videos, GIFs and audio\n"
    "media_player=mpv\n"
    "# Minutes between automatic refreshes of the timelines (0 = never)\n"
    "refresh_minutes=5\n"
    "# Minutes between checks of the notifications (0 = never)\n"
    "notif_minutes=2\n"
    "# Posts kept in memory in each column; older ones are dropped\n"
    "max_posts=100\n"
    "# Visible columns, any of: home, notifications, local, federated, explore\n"
    "columns=" DEFAULT_COLUMNS "\n"
    "# Colors: system, light or dark\n"
    "theme=system\n"
    "# Posts: classic (simple, with lines) or styled (rounded cards)\n"
    "view=styled\n"
    "# Thumbnails: always, click (load when clicked) or never\n"
    "thumbnails=always\n"
    "# Open content warnings by default\n"
    "expand_cw=false\n"
    "# Show sensitive media without a click\n"
    "show_sensitive=false\n";

static char *ini_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "elephant", "elephant.ini", NULL);
}

static char *get_str(GKeyFile *kf, const char *key, const char *def)
{
    char *v = g_key_file_get_string(kf, "general", key, NULL);
    if (v && *g_strstrip(v))
        return v;
    g_free(v);
    return g_strdup(def);
}

static int get_int(GKeyFile *kf, const char *key, int def, int min, int max)
{
    GError *err = NULL;
    int v = g_key_file_get_integer(kf, "general", key, &err);
    if (err) {
        g_error_free(err);
        return def;
    }
    return CLAMP(v, min, max);
}

static gboolean get_bool(GKeyFile *kf, const char *key, gboolean def)
{
    GError *err = NULL;
    gboolean v = g_key_file_get_boolean(kf, "general", key, &err);
    if (err) {
        g_error_free(err);
        return def;
    }
    return v;
}

const char *config_thumbs_name(ThumbMode m)
{
    return m == THUMBS_NEVER ? "never" : m == THUMBS_CLICK ? "click" : "always";
}

void config_load(void)
{
    char *path = ini_path();
    char *dir = g_path_get_dirname(path);
    GKeyFile *kf = g_key_file_new();
    char *cols, *thumbs;

    if (!g_key_file_load_from_file(kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL)) {
        /* First run: write a commented file that is easy to edit. */
        g_mkdir_with_parents(dir, 0700);
        g_file_set_contents(path, DEFAULT_FILE, -1, NULL);
        g_key_file_load_from_data(kf, DEFAULT_FILE, -1, G_KEY_FILE_KEEP_COMMENTS, NULL);
    }

    config.browser = get_str(kf, "browser", "xdg-open");
    config.media_player = get_str(kf, "media_player", "mpv");
    config.refresh_minutes = get_int(kf, "refresh_minutes", 5, 0, 1440);
    config.notif_minutes = get_int(kf, "notif_minutes", 2, 0, 1440);
    config.max_posts = get_int(kf, "max_posts", 100, 40, 2000);
    /* An empty value is valid: no column is shown. */
    cols = g_key_file_get_string(kf, "general", "columns", NULL);
    config.columns = g_strsplit_set(cols ? cols : DEFAULT_COLUMNS, ";, ", -1);
    g_free(cols);
    config.theme = get_str(kf, "theme", "system");
    config.view = get_str(kf, "view", "styled");
    thumbs = get_str(kf, "thumbnails", "always");
    config.thumbnails = strcmp(thumbs, "never") == 0 ? THUMBS_NEVER
                      : strcmp(thumbs, "click") == 0 ? THUMBS_CLICK : THUMBS_ALWAYS;
    g_free(thumbs);
    config.expand_cw = get_bool(kf, "expand_cw", FALSE);
    config.show_sensitive = get_bool(kf, "show_sensitive", FALSE);

    g_key_file_free(kf);
    g_free(dir);
    g_free(path);
}

void config_save(void)
{
    char *path = ini_path();
    GKeyFile *kf = g_key_file_new();
    char *joined, *data;

    /* Reload the file so its comments (and unknown keys) are kept. */
    g_key_file_load_from_file(kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_string(kf, "general", "browser", config.browser);
    g_key_file_set_string(kf, "general", "media_player", config.media_player);
    g_key_file_set_integer(kf, "general", "refresh_minutes", config.refresh_minutes);
    g_key_file_set_integer(kf, "general", "notif_minutes", config.notif_minutes);
    g_key_file_set_integer(kf, "general", "max_posts", config.max_posts);
    joined = g_strjoinv(";", config.columns);
    g_key_file_set_string(kf, "general", "columns", joined);
    g_free(joined);
    g_key_file_set_string(kf, "general", "theme", config.theme);
    g_key_file_set_string(kf, "general", "view", config.view);
    g_key_file_set_string(kf, "general", "thumbnails", config_thumbs_name(config.thumbnails));
    g_key_file_set_boolean(kf, "general", "expand_cw", config.expand_cw);
    g_key_file_set_boolean(kf, "general", "show_sensitive", config.show_sensitive);

    data = g_key_file_to_data(kf, NULL, NULL);
    g_file_set_contents(path, data, -1, NULL);
    g_free(data);
    g_key_file_free(kf);
    g_free(path);
}

void config_set_str(char **slot, const char *value)
{
    g_free(*slot);
    *slot = g_strdup(value);
}

gboolean config_has_column(const char *id)
{
    char **c;
    for (c = config.columns; c && *c; c++)
        if (strcmp(*c, id) == 0)
            return TRUE;
    return FALSE;
}

void config_set_column(const char *id, gboolean visible)
{
    GPtrArray *a = g_ptr_array_new();
    char **c;

    for (c = config.columns; c && *c; c++)
        if (**c && strcmp(*c, id) != 0)
            g_ptr_array_add(a, g_strdup(*c));
    if (visible)
        g_ptr_array_add(a, g_strdup(id));
    g_ptr_array_add(a, NULL);
    g_strfreev(config.columns);
    config.columns = (char **)g_ptr_array_free(a, FALSE);
    config_save();
}

gboolean config_spawn(const char *command, const char *uri, GError **err)
{
    int argc = 0;
    char **argv = NULL;
    char **full;
    gboolean ok;
    int i;

    if (!g_shell_parse_argv(command, &argc, &argv, err))
        return FALSE;
    full = g_new0(char *, argc + 2);
    for (i = 0; i < argc; i++)
        full[i] = argv[i];
    full[argc] = (char *)uri;
    ok = g_spawn_async(NULL, full, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, err);
    g_free(full);
    g_strfreev(argv);
    return ok;
}
