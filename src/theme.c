/* Elephant - themes
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Themes are plain GTK2 rc styles, so they cost no memory. They are bound
 * to widget names: Elephant names each of its windows "elephant-dark",
 * "elephant-light" or "elephant", and the rc rules match those names. That
 * way the theme can change while running (styles parsed with
 * gtk_rc_parse_string can never be removed, but names can change).
 */
#include "common.h"
#include "theme.h"

#include <string.h>

static ThemeKind current_theme = THEME_SYSTEM;
static ViewKind current_view = VIEW_STYLED;

/* Colors taken from the Mastodon web interface. */
static const char *RC =
    "style \"elephant-dark\" {\n"
    "  bg[NORMAL]      = \"#191b22\"\n"
    "  bg[PRELIGHT]    = \"#313543\"\n"
    "  bg[ACTIVE]      = \"#282c37\"\n"
    "  bg[SELECTED]    = \"#595aff\"\n"
    "  bg[INSENSITIVE] = \"#1f232b\"\n"
    "  fg[NORMAL]      = \"#d9e1e8\"\n"
    "  fg[PRELIGHT]    = \"#ffffff\"\n"
    "  fg[ACTIVE]      = \"#d9e1e8\"\n"
    "  fg[SELECTED]    = \"#ffffff\"\n"
    "  fg[INSENSITIVE] = \"#606984\"\n"
    "  base[NORMAL]      = \"#282c37\"\n"
    "  base[PRELIGHT]    = \"#313543\"\n"
    "  base[ACTIVE]      = \"#444b5d\"\n"
    "  base[SELECTED]    = \"#595aff\"\n"
    "  base[INSENSITIVE] = \"#1f232b\"\n"
    "  text[NORMAL]      = \"#ecf0f4\"\n"
    "  text[PRELIGHT]    = \"#ffffff\"\n"
    "  text[ACTIVE]      = \"#ffffff\"\n"
    "  text[SELECTED]    = \"#ffffff\"\n"
    "  text[INSENSITIVE] = \"#606984\"\n"
    "  GtkWidget::link-color = \"#8c8dff\"\n"
    "  GtkWidget::visited-link-color = \"#8c8dff\"\n"
    "  GtkWidget::cursor-color = \"#ecf0f4\"\n"
    "}\n"
    "style \"elephant-light\" {\n"
    "  bg[NORMAL]      = \"#eff3f5\"\n"
    "  bg[PRELIGHT]    = \"#ffffff\"\n"
    "  bg[ACTIVE]      = \"#d9e1e8\"\n"
    "  bg[SELECTED]    = \"#6364ff\"\n"
    "  bg[INSENSITIVE] = \"#e6ebf0\"\n"
    "  fg[NORMAL]      = \"#282c37\"\n"
    "  fg[PRELIGHT]    = \"#000000\"\n"
    "  fg[ACTIVE]      = \"#282c37\"\n"
    "  fg[SELECTED]    = \"#ffffff\"\n"
    "  fg[INSENSITIVE] = \"#9baec8\"\n"
    "  base[NORMAL]      = \"#ffffff\"\n"
    "  base[SELECTED]    = \"#6364ff\"\n"
    "  base[ACTIVE]      = \"#6364ff\"\n"
    "  base[INSENSITIVE] = \"#eff3f5\"\n"
    "  text[NORMAL]      = \"#282c37\"\n"
    "  text[SELECTED]    = \"#ffffff\"\n"
    "  text[ACTIVE]      = \"#ffffff\"\n"
    "  GtkWidget::link-color = \"#563acc\"\n"
    "  GtkWidget::visited-link-color = \"#563acc\"\n"
    "}\n"
    "widget \"elephant-dark*\" style \"elephant-dark\"\n"
    "widget \"elephant-light*\" style \"elephant-light\"\n";

void theme_init(void)
{
    gtk_rc_parse_string(RC);
}

ThemeKind theme_get(void) { return current_theme; }
void theme_set(ThemeKind k) { current_theme = k; }
ViewKind view_get(void) { return current_view; }
void view_set(ViewKind v) { current_view = v; }

void theme_apply_to(GtkWidget *toplevel)
{
    const char *name = current_theme == THEME_DARK  ? "elephant-dark"
                     : current_theme == THEME_LIGHT ? "elephant-light"
                     : "elephant";
    GtkWidget *w = toplevel;

    /* A menu lives in its own popup window: name that window. */
    if (GTK_IS_MENU(toplevel))
        w = GTK_MENU(toplevel)->toplevel;
    gtk_widget_set_name(w, name);
    gtk_widget_reset_rc_styles(w);
}

const char *theme_secondary(void)
{
    switch (current_theme) {
    case THEME_DARK:  return "#9baec8";
    case THEME_LIGHT: return "#606984";
    default:          return "#808080";
    }
}

GtkWidget *theme_action_image(const char *icon_name, const char *stock, GtkIconSize size)
{
    if (gtk_icon_theme_has_icon(gtk_icon_theme_get_default(), icon_name))
        return gtk_image_new_from_icon_name(icon_name, size);
    return gtk_image_new_from_stock(stock, size);
}

/* Posts are named "elephant-post": a style for that name sets their font.
 * A style redefined with the same name replaces the old one. */
void theme_set_post_font(const char *font)
{
    char *sys = NULL, *rc;

    if (!font || !*font)
        g_object_get(gtk_settings_get_default(), "gtk-font-name", &sys, NULL);
    rc = g_strdup_printf("style \"elephant-post-font\" { font_name = \"%s\" }\n"
                         "widget \"*elephant-post*\" style \"elephant-post-font\"\n",
                         font && *font ? font : (sys ? sys : "Sans 10"));
    gtk_rc_parse_string(rc);
    gtk_rc_reset_styles(gtk_settings_get_default());
    g_free(rc);
    g_free(sys);
}

const char *theme_name(ThemeKind k)
{
    return k == THEME_DARK ? "dark" : k == THEME_LIGHT ? "light" : "system";
}

const char *view_name(ViewKind v)
{
    return v == VIEW_CLASSIC ? "classic" : "styled";
}

ThemeKind theme_from_name(const char *s)
{
    if (s && strcmp(s, "dark") == 0)
        return THEME_DARK;
    if (s && strcmp(s, "light") == 0)
        return THEME_LIGHT;
    return THEME_SYSTEM;
}

ViewKind view_from_name(const char *s)
{
    return s && strcmp(s, "classic") == 0 ? VIEW_CLASSIC : VIEW_STYLED;
}
