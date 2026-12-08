/* Elephant - Mastodon HTML to Pango markup
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Mastodon sends post content as sanitized HTML: <p>, <br>, <a> and
 * <span class="invisible|ellipsis"> for shortened links. Other servers
 * (Akkoma, GoToSocial) may add <b>, <i>, <code>, <pre>, <blockquote>,
 * lists and headings. Everything else is dropped, keeping its text.
 */
#include "common.h"
#include "html.h"

#include <pango/pango.h>
#include <string.h>

typedef enum { SPAN_NORMAL, SPAN_INVISIBLE, SPAN_ELLIPSIS } SpanKind;

typedef struct {
    char *html;        /* html tag that opened it */
    const char *pango; /* pango tag name, NULL if nothing was emitted */
} Open;

typedef struct {
    GString *out;
    gboolean plain;     /* produce plain text instead of markup */
    gboolean no_links;  /* omit <a> (only used to validate the markup) */
    gboolean has_text;  /* something visible was written */
    gboolean last_space;
    int pending_nl;     /* line breaks waiting for the next text */
    int invisible;      /* depth of invisible spans */
    int in_pre;
    int in_link;
    int skip_raw;       /* inside <script>/<style> */
    GArray *spans;      /* SpanKind */
    GPtrArray *open;    /* Open* */
} State;

/* ------------------------------------------------------------ entities */

static GString *decode_entities(const char *s, gsize len)
{
    GString *r = g_string_sized_new(len);
    gsize i = 0;

    while (i < len) {
        if (s[i] == '&') {
            const char *semi = memchr(s + i, ';', MIN(len - i, (gsize)12));
            if (semi) {
                gsize n = (gsize)(semi - (s + i)) - 1;   /* name length */
                const char *name = s + i + 1;
                gunichar u = 0;

                if (n > 1 && name[0] == '#') {
                    if (name[1] == 'x' || name[1] == 'X')
                        u = (gunichar)g_ascii_strtoull(name + 2, NULL, 16);
                    else
                        u = (gunichar)g_ascii_strtoull(name + 1, NULL, 10);
                } else if (n == 3 && strncmp(name, "amp", 3) == 0) u = '&';
                else if (n == 2 && strncmp(name, "lt", 2) == 0)    u = '<';
                else if (n == 2 && strncmp(name, "gt", 2) == 0)    u = '>';
                else if (n == 4 && strncmp(name, "quot", 4) == 0)  u = '"';
                else if (n == 4 && strncmp(name, "apos", 4) == 0)  u = '\'';
                else if (n == 4 && strncmp(name, "nbsp", 4) == 0)  u = 0xA0;
                else if (n == 6 && strncmp(name, "hellip", 6) == 0) u = 0x2026;

                if (u && g_unichar_validate(u)) {
                    g_string_append_unichar(r, u);
                    i += n + 2;
                    continue;
                }
            }
        }
        g_string_append_c(r, s[i]);
        i++;
    }
    return r;
}

/* --------------------------------------------------------------- output */

static void flush_breaks(State *st)
{
    if (st->has_text)
        while (st->pending_nl-- > 0)
            g_string_append_c(st->out, '\n');
    st->pending_nl = 0;
}

static void request_break(State *st, int n)
{
    if (st->pending_nl < n)
        st->pending_nl = n;
    st->last_space = TRUE;
}

static void append_escaped(State *st, const char *s, gssize len)
{
    if (st->plain) {
        g_string_append_len(st->out, s, len);
    } else {
        char *e = g_markup_escape_text(s, len);
        g_string_append(st->out, e);
        g_free(e);
    }
}

static void emit_text(State *st, const char *raw, gsize len)
{
    GString *t;
    const char *p, *end;

    if (st->invisible > 0 || st->skip_raw > 0)
        return;
    t = decode_entities(raw, len);
    p = t->str;
    end = t->str + t->len;

    if (st->in_pre) {
        if (t->len) {
            flush_breaks(st);
            append_escaped(st, t->str, (gssize)t->len);
            st->has_text = TRUE;
        }
        g_string_free(t, TRUE);
        return;
    }
    /* Collapse whitespace like a browser does. */
    while (p < end) {
        const char *q = p;
        if (g_ascii_isspace(*p)) {
            while (p < end && g_ascii_isspace(*p))
                p++;
            if (!st->last_space && st->has_text && st->pending_nl == 0) {
                g_string_append_c(st->out, ' ');
                st->last_space = TRUE;
            }
            continue;
        }
        while (q < end && !g_ascii_isspace(*q))
            q++;
        flush_breaks(st);
        append_escaped(st, p, q - p);
        st->has_text = TRUE;
        st->last_space = FALSE;
        p = q;
    }
    g_string_free(t, TRUE);
}

static void emit_literal(State *st, const char *s)
{
    emit_text(st, s, strlen(s));
}

static void open_pango(State *st, const char *html, const char *pango,
                       const char *attrs)
{
    Open *o = g_new0(Open, 1);
    o->html = g_strdup(html);
    if (!st->plain && pango) {
        o->pango = pango;
        g_string_append_printf(st->out, "<%s%s>", pango, attrs ? attrs : "");
    }
    g_ptr_array_add(st->open, o);
}

static void close_open(State *st, Open *o)
{
    if (o->pango)
        g_string_append_printf(st->out, "</%s>", o->pango);
    if (strcmp(o->html, "a") == 0)
        st->in_link--;
    else if (strcmp(o->html, "pre") == 0)
        st->in_pre--;
    g_free(o->html);
    g_free(o);
}

/* Closes the most recent matching tag and anything left open inside it. */
static void close_tag(State *st, const char *html)
{
    int i;

    for (i = (int)st->open->len - 1; i >= 0; i--) {
        Open *o = g_ptr_array_index(st->open, i);
        if (strcmp(o->html, html) == 0)
            break;
    }
    if (i < 0)
        return;
    while ((int)st->open->len > i) {
        Open *o = g_ptr_array_index(st->open, st->open->len - 1);
        g_ptr_array_remove_index(st->open, st->open->len - 1);
        close_open(st, o);
    }
}

/* ----------------------------------------------------------------- tags */

/* Finds attribute `want` in the text after the tag name. */
static char *get_attr(const char *a, gsize len, const char *want)
{
    const char *p = a, *end = a + len;
    gsize wl = strlen(want);

    while (p < end) {
        const char *ns, *vs;
        gsize nl, vl = 0;

        while (p < end && (g_ascii_isspace(*p) || *p == '/'))
            p++;
        ns = p;
        while (p < end && *p != '=' && !g_ascii_isspace(*p) && *p != '/')
            p++;
        nl = (gsize)(p - ns);
        while (p < end && g_ascii_isspace(*p))
            p++;
        vs = NULL;
        if (p < end && *p == '=') {
            p++;
            while (p < end && g_ascii_isspace(*p))
                p++;
            if (p < end && (*p == '"' || *p == '\'')) {
                char q = *p++;
                vs = p;
                while (p < end && *p != q)
                    p++;
                vl = (gsize)(p - vs);
                if (p < end)
                    p++;
            } else {
                vs = p;
                while (p < end && !g_ascii_isspace(*p))
                    p++;
                vl = (gsize)(p - vs);
            }
        }
        if (nl == 0) {
            if (p < end && vs == NULL)
                p++;
            continue;
        }
        if (nl == wl && g_ascii_strncasecmp(ns, want, wl) == 0)
            return vs ? g_string_free(decode_entities(vs, vl), FALSE) : g_strdup("");
    }
    return NULL;
}

static gboolean has_class(const char *attrs, gsize len, const char *cls)
{
    char *c = get_attr(attrs, len, "class");
    gboolean found = FALSE;

    if (c) {
        char **v = g_strsplit_set(c, " \t", -1), **p;
        for (p = v; *p; p++)
            if (strcmp(*p, cls) == 0)
                found = TRUE;
        g_strfreev(v);
        g_free(c);
    }
    return found;
}

static gboolean is_heading(const char *n)
{
    return n[0] == 'h' && n[1] >= '1' && n[1] <= '6' && n[2] == '\0';
}

static void handle_tag(State *st, const char *t, gsize len)
{
    gboolean closing = FALSE;
    char name[16];
    gsize i = 0, n = 0;
    const char *attrs;
    gsize alen;

    if (len && t[0] == '/') {
        closing = TRUE;
        i = 1;
    }
    while (i < len && (g_ascii_isalnum(t[i])) && n < sizeof name - 1)
        name[n++] = g_ascii_tolower(t[i++]);
    name[n] = '\0';
    if (n == 0)
        return;
    attrs = t + i;
    alen = len - i;

    if (strcmp(name, "script") == 0 || strcmp(name, "style") == 0) {
        st->skip_raw += closing ? -1 : 1;
        if (st->skip_raw < 0)
            st->skip_raw = 0;
        return;
    }

    if (strcmp(name, "br") == 0) {
        if (st->invisible == 0) {
            st->pending_nl++;
            st->last_space = TRUE;
        }
        return;
    }
    if (strcmp(name, "p") == 0 || strcmp(name, "div") == 0 ||
        strcmp(name, "ul") == 0 || strcmp(name, "ol") == 0 ||
        strcmp(name, "blockquote") == 0) {
        request_break(st, 2);
        return;
    }
    if (strcmp(name, "li") == 0) {
        if (!closing) {
            request_break(st, 1);
            emit_literal(st, "\xe2\x80\xa2 ");   /* bullet */
            st->last_space = TRUE;
        }
        return;
    }
    if (strcmp(name, "img") == 0) {
        /* Custom emoji from some servers come as <img alt=":name:">. */
        char *alt = get_attr(attrs, alen, "alt");
        if (alt) {
            emit_literal(st, alt);
            g_free(alt);
        }
        return;
    }
    if (strcmp(name, "span") == 0) {
        SpanKind k = SPAN_NORMAL;
        if (!closing) {
            if (has_class(attrs, alen, "invisible"))
                k = SPAN_INVISIBLE;
            else if (has_class(attrs, alen, "ellipsis"))
                k = SPAN_ELLIPSIS;
            g_array_append_val(st->spans, k);
            if (k == SPAN_INVISIBLE)
                st->invisible++;
        } else if (st->spans->len) {
            k = g_array_index(st->spans, SpanKind, st->spans->len - 1);
            g_array_set_size(st->spans, st->spans->len - 1);
            if (k == SPAN_INVISIBLE && st->invisible > 0)
                st->invisible--;
            else if (k == SPAN_ELLIPSIS)
                emit_literal(st, "\xe2\x80\xa6");   /* … */
        }
        return;
    }

    if (closing) {
        if (is_heading(name) || strcmp(name, "pre") == 0)
            request_break(st, 2);
        close_tag(st, name);
        return;
    }

    if (strcmp(name, "a") == 0) {
        char *href = get_attr(attrs, alen, "href");
        if (href && *href && st->in_link == 0 && !st->no_links) {
            char *esc = g_markup_escape_text(href, -1);
            char *a = g_strdup_printf(" href=\"%s\"", esc);
            /* Pending line breaks go before the link, not inside it. */
            flush_breaks(st);
            open_pango(st, "a", "a", a);
            g_free(a);
            g_free(esc);
        } else {
            open_pango(st, "a", NULL, NULL);
        }
        st->in_link++;
        g_free(href);
        return;
    }
    if (is_heading(name)) {
        request_break(st, 2);
        flush_breaks(st);
        open_pango(st, name, "b", NULL);
        return;
    }
    if (strcmp(name, "pre") == 0) {
        request_break(st, 2);
        flush_breaks(st);
        open_pango(st, "pre", "tt", NULL);
        st->in_pre++;
        return;
    }

    flush_breaks(st);
    if (strcmp(name, "b") == 0 || strcmp(name, "strong") == 0)
        open_pango(st, name, "b", NULL);
    else if (strcmp(name, "i") == 0 || strcmp(name, "em") == 0 ||
             strcmp(name, "cite") == 0)
        open_pango(st, name, "i", NULL);
    else if (strcmp(name, "code") == 0)
        open_pango(st, name, "tt", NULL);
    else if (strcmp(name, "s") == 0 || strcmp(name, "del") == 0 ||
             strcmp(name, "strike") == 0)
        open_pango(st, name, "s", NULL);
    else if (strcmp(name, "u") == 0)
        open_pango(st, name, "u", NULL);
    else if (strcmp(name, "sub") == 0 || strcmp(name, "sup") == 0 ||
             strcmp(name, "small") == 0)
        open_pango(st, name, name, NULL);
    /* Any other tag is ignored; its text is kept. */
}

/* ---------------------------------------------------------------- parse */

static char *convert(const char *html, gboolean plain, gboolean no_links)
{
    State st;
    const char *p, *end;

    memset(&st, 0, sizeof st);
    st.out = g_string_new(NULL);
    st.plain = plain;
    st.no_links = no_links;
    st.last_space = TRUE;
    st.spans = g_array_new(FALSE, FALSE, sizeof(SpanKind));
    st.open = g_ptr_array_new();

    p = html ? html : "";
    end = p + strlen(p);
    while (p < end) {
        if (*p == '<') {
            const char *q;
            char quote = 0;

            if (strncmp(p, "<!--", 4) == 0) {
                const char *c = strstr(p + 4, "-->");
                p = c ? c + 3 : end;
                continue;
            }
            for (q = p + 1; q < end; q++) {
                if (quote) {
                    if (*q == quote)
                        quote = 0;
                } else if (*q == '"' || *q == '\'') {
                    quote = *q;
                } else if (*q == '>') {
                    break;
                }
            }
            if (q >= end)
                break;                       /* unterminated tag: stop */
            handle_tag(&st, p + 1, (gsize)(q - p - 1));
            p = q + 1;
        } else {
            const char *q = memchr(p, '<', (gsize)(end - p));
            if (!q)
                q = end;
            emit_text(&st, p, (gsize)(q - p));
            p = q;
        }
    }
    while (st.open->len) {
        Open *o = g_ptr_array_index(st.open, st.open->len - 1);
        g_ptr_array_remove_index(st.open, st.open->len - 1);
        close_open(&st, o);
    }
    g_ptr_array_free(st.open, TRUE);
    g_array_free(st.spans, TRUE);
    return g_strchomp(g_string_free(st.out, FALSE));
}

char *html_to_text(const char *html)
{
    return convert(html, TRUE, TRUE);
}

char *html_to_pango(const char *html)
{
    char *markup = convert(html, FALSE, FALSE);
    /* <a> is understood by GtkLabel, not by Pango, so the check is done on
     * the same markup without links (links are always well nested). */
    char *check = convert(html, FALSE, TRUE);
    gboolean ok = pango_parse_markup(check, -1, 0, NULL, NULL, NULL, NULL);

    g_free(check);
    /* Never hand GTK broken markup: fall back to escaped plain text. */
    if (!ok) {
        char *text = convert(html, TRUE, TRUE);
        g_free(markup);
        markup = g_markup_escape_text(text, -1);
        g_free(text);
    }
    return markup;
}
