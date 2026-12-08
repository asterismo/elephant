/* Elephant - settings
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 */
#include "common.h"
#include "config.h"

#include <glib/gstdio.h>
#include <string.h>

Config config;

#define DEFAULT_COLUMNS "home;notifications;local;explore"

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

void config_load(void)
{
    char *dir = g_build_filename(g_get_user_config_dir(), "elephant", NULL);
    char *path = ini_path();
    GKeyFile *kf = g_key_file_new();
    gboolean exists = g_key_file_load_from_file(kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    char *cols;

    config.browser = get_str(kf, "browser", "xdg-open");
    config.media_player = get_str(kf, "media_player", "mpv");
    config.refresh_minutes = get_int(kf, "refresh_minutes", 5, 0, 1440);
    config.max_posts = get_int(kf, "max_posts", 100, 40, 2000);
    /* An empty value is valid: no column is shown. */
    cols = g_key_file_get_string(kf, "general", "columns", NULL);
    config.columns = g_strsplit_set(cols ? cols : DEFAULT_COLUMNS, ";, ", -1);
    g_free(cols);

    /* Write a commented default file the first time, so it can be edited. */
    if (!exists) {
        const char *def =
            "# Elephant settings\n"
            "[general]\n"
            "# Command used to open web links (the URL is added at the end)\n"
            "browser=xdg-open\n"
            "# Command used to play videos, GIFs and audio\n"
            "media_player=mpv\n"
            "# Minutes between automatic refreshes (0 = never)\n"
            "refresh_minutes=5\n"
            "# Posts kept in memory in each column; older ones are dropped\n"
            "max_posts=100\n"
            "# Visible columns, in any of: home, notifications, local, federated, explore\n"
            "# (also chosen from the View menu)\n"
            "columns=" DEFAULT_COLUMNS "\n";
        g_mkdir_with_parents(dir, 0700);
        g_file_set_contents(path, def, -1, NULL);
    }
    g_key_file_free(kf);
    g_free(path);
    g_free(dir);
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
    char **c, *joined, *path = ini_path();
    GKeyFile *kf = g_key_file_new();

    for (c = config.columns; c && *c; c++)
        if (**c && strcmp(*c, id) != 0)
            g_ptr_array_add(a, g_strdup(*c));
    if (visible)
        g_ptr_array_add(a, g_strdup(id));
    g_ptr_array_add(a, NULL);
    g_strfreev(config.columns);
    config.columns = (char **)g_ptr_array_free(a, FALSE);

    /* Rewrite only this key; comments and other settings are kept. */
    g_key_file_load_from_file(kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    joined = g_strjoinv(";", config.columns);
    g_key_file_set_string(kf, "general", "columns", joined);
    {
        char *data = g_key_file_to_data(kf, NULL, NULL);
        g_file_set_contents(path, data, -1, NULL);
        g_free(data);
    }
    g_free(joined);
    g_key_file_free(kf);
    g_free(path);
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
