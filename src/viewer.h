/* Elephant - window to look at the pictures of a post. */
#ifndef ELEPHANT_VIEWER_H
#define ELEPHANT_VIEWER_H

void viewer_show(const char *url, const char *alt_text);

/* Several pictures in one window, with arrows to go from one to the
 * next. alts may be NULL; start: the one shown first. */
void viewer_show_gallery(const char *const *urls, const char *const *alts, int n, int start);

#endif
