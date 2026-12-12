/* Elephant - color themes (System / Light / Dark) and post styles
 * (Classic / Styled). */
#ifndef ELEPHANT_THEME_H
#define ELEPHANT_THEME_H

#include <gtk/gtk.h>

typedef enum { THEME_SYSTEM, THEME_LIGHT, THEME_DARK } ThemeKind;
typedef enum { VIEW_CLASSIC, VIEW_STYLED } ViewKind;

/* Loads the theme definitions once, at start. */
void theme_init(void);

ThemeKind theme_get(void);
void      theme_set(ThemeKind k);
ViewKind  view_get(void);
void      view_set(ViewKind v);

/* Applies the current theme to a toplevel window (or a menu) and its
 * children. Call it for every window Elephant creates. */
void theme_apply_to(GtkWidget *toplevel);

/* Color for secondary text (handles, times, counters), as "#rrggbb". */
const char *theme_secondary(void);

/* An image with Elephant's own action icon (elephant-refresh,
 * elephant-go-top), or the stock one if it is not installed. Elephant
 * draws its own because in some icon themes these are dark grey and
 * disappear with the dark theme. */
GtkWidget *theme_action_image(const char *icon_name, const char *stock, GtkIconSize size);

/* The font of the posts (a Pango font name such as "DejaVu Sans Mono
 * 10"); NULL or "" for the system's. Changes it at once, also in the
 * windows already open. */
void theme_set_post_font(const char *font);

const char *theme_name(ThemeKind k);   /* "system", "light", "dark" */
const char *view_name(ViewKind v);     /* "classic", "styled" */
ThemeKind   theme_from_name(const char *s);
ViewKind    view_from_name(const char *s);

#endif
