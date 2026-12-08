/* Elephant - color emojis. */
#ifndef ELEPHANT_EMOJI_H
#define ELEPHANT_EMOJI_H

/* Loads the color emoji font that comes with Elephant (Noto Color Emoji)
 * into fontconfig, only for this process. Call it before gtk_init(). */
void emoji_init(void);

/* Wraps the emojis of a Pango markup text in <span font_family="...">
 * so they are drawn in color. Free with g_free. */
char *emoji_markup(const char *markup);

#endif
