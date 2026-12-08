/* Elephant - converts the small, sanitized HTML of Mastodon posts into
 * Pango markup for a GtkLabel. This is not a web engine: it only knows
 * paragraphs, line breaks, links and a few inline styles. */
#ifndef ELEPHANT_HTML_H
#define ELEPHANT_HTML_H

/* Returns newly allocated, always-valid Pango markup. */
char *html_to_pango(const char *html);

/* Plain text (no markup) version, for tooltips and fallbacks. */
char *html_to_text(const char *html);

#endif
