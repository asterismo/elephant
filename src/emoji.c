/* Elephant - color emojis
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Same approach as RhinoChat: Elephant comes with Noto Color Emoji (OFL)
 * in data/fonts and registers it in fontconfig only for this process, so
 * emojis are in color even when the system has no emoji font (Slackware
 * 15 has none, and without it Pango draws boxes with the code points).
 * Emojis in the markup are wrapped in a <span> with that family so Pango
 * does not take them from DejaVu, which has some in black and white.
 *
 * The font file is mapped by fontconfig/FreeType (shared, file-backed
 * memory) and only the glyphs that appear are rendered.
 */
#include "common.h"
#include "emoji.h"

#include <fontconfig/fontconfig.h>
#include <string.h>

#define FONT_FILE   "NotoColorEmoji.ttf"
#define FONT_FAMILY "Noto Color Emoji"

#ifndef ELEPHANT_DATADIR
#define ELEPHANT_DATADIR "/usr/local/share"
#endif

static char *family;   /* family used for emojis, or NULL */

static gboolean add_font(const char *path)
{
    if (!g_file_test(path, G_FILE_TEST_IS_REGULAR))
        return FALSE;
    return FcConfigAppFontAddFile(FcConfigGetCurrent(), (const FcChar8 *)path) == FcTrue;
}

/* A color emoji font already installed in the system, if any. */
static char *system_color_family(void)
{
    FcPattern *pat = FcPatternCreate();
    FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, NULL);
    FcFontSet *fs;
    char *res = NULL;
    int i;

    FcPatternAddBool(pat, FC_COLOR, FcTrue);
    fs = FcFontList(NULL, pat, os);
    for (i = 0; fs && i < fs->nfont && !res; i++) {
        FcChar8 *f;
        if (FcPatternGetString(fs->fonts[i], FC_FAMILY, 0, &f) == FcResultMatch &&
            strstr((const char *)f, "moji"))
            res = g_strdup((const char *)f);
    }
    if (fs)
        FcFontSetDestroy(fs);
    FcObjectSetDestroy(os);
    FcPatternDestroy(pat);
    return res;
}

void emoji_init(void)
{
    /* Installed copy, the source folder, or RhinoChat's copy (same file). */
    char *cand[5];
    int i;

    cand[0] = g_build_filename(ELEPHANT_DATADIR, "elephant", "fonts", FONT_FILE, NULL);
    cand[1] = g_strdup("data/fonts/" FONT_FILE);
    cand[2] = g_strdup("/usr/share/rhinochat/fonts/" FONT_FILE);
    cand[3] = g_strdup("/usr/local/share/rhinochat/fonts/" FONT_FILE);
    cand[4] = NULL;
    if (!FcInit())
        goto out;
    for (i = 0; cand[i] && !family; i++)
        if (add_font(cand[i]))
            family = g_strdup(FONT_FAMILY);
    if (!family)
        family = system_color_family();
out:
    for (i = 0; cand[i]; i++)
        g_free(cand[i]);
}

/* ------------------------------------------------------------------ */
/* recognizing emojis (from RhinoChat)                                 */

static gboolean is_strong(gunichar c)
{
    return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF) ||
           (c >= 0x2300 && c <= 0x23FF) || (c >= 0x2B00 && c <= 0x2BFF) ||
           c == 0x3030 || c == 0x303D || c == 0x3297 || c == 0x3299;
}

/* pieces that only go attached to an emoji: ZWJ, variation selector,
 * keycap, flag tags and skin tones */
static gboolean is_join(gunichar c)
{
    return c == 0x200D || c == 0xFE0F || c == 0x20E3 ||
           (c >= 0xE0020 && c <= 0xE007F) || (c >= 0x1F3FB && c <= 0x1F3FF);
}

/* Does an emoji start at p? (a strong one, or anything followed by
 * U+FE0F or U+20E3, like ❤️ or 1️⃣) */
static gboolean starts_emoji(const char *p)
{
    gunichar c = g_utf8_get_char(p), n;

    if (!c || is_join(c))
        return FALSE;
    if (is_strong(c))
        return TRUE;
    n = g_utf8_get_char(g_utf8_next_char(p));
    return n == 0xFE0F || n == 0x20E3;
}

/* end of the run of emojis that starts at p */
static const char *run_end(const char *p)
{
    gunichar prev = 0;

    while (*p) {
        gunichar c = g_utf8_get_char(p);
        if (!is_join(c) && prev != 0x200D && !starts_emoji(p))
            break;
        prev = c;
        p = g_utf8_next_char(p);
    }
    return p;
}

char *emoji_markup(const char *markup)
{
    GString *s;
    const char *p = markup;

    if (!family || !markup || !g_utf8_validate(markup, -1, NULL))
        return g_strdup(markup);
    s = g_string_new(NULL);
    while (*p) {
        if (*p == '<') {
            const char *e = strchr(p, '>');
            e = e ? e + 1 : p + strlen(p);
            g_string_append_len(s, p, e - p);
            p = e;
        } else if (*p == '&') {
            const char *e = strchr(p, ';');
            e = e ? e + 1 : p + 1;
            g_string_append_len(s, p, e - p);
            p = e;
        } else if (starts_emoji(p)) {
            const char *e = run_end(p);
            g_string_append_printf(s, "<span font_family=\"%s\">", family);
            g_string_append_len(s, p, e - p);
            g_string_append(s, "</span>");
            p = e;
        } else {
            const char *e = g_utf8_next_char(p);
            g_string_append_len(s, p, e - p);
            p = e;
        }
    }
    return g_string_free(s, FALSE);
}
