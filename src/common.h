/* Elephant - a lightweight Mastodon client in C/GTK2
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 */
#ifndef ELEPHANT_COMMON_H
#define ELEPHANT_COMMON_H

#include <glib.h>

#define ELEPHANT_VERSION "0.2.1"
#define ELEPHANT_UA      "Elephant/" ELEPHANT_VERSION " (GTK2)"

#ifdef ENABLE_NLS
#  include <glib/gi18n.h>
#else
#  define _(s)  (s)
#  define N_(s) (s)
#  define ngettext(s, p, n) ((n) == 1 ? (s) : (p))
#endif

/* Releases freed memory back to the system where the C library allows it
 * (glibc only; on NetBSD this is a no-op). */
void elephant_trim_memory(void);

#endif
