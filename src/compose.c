/* Elephant - new post
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * A window with the text, a counter with the server's limit, content
 * warning, visibility, language, poll and attachments (each with its
 * description). While typing @name or #tag, a list under the cursor
 * suggests accounts or hashtags from the server (arrows, Enter/Tab, Esc).
 *
 * Publishing: the attachments are uploaded first (POST /api/v2/media,
 * waiting while the server processes videos), then the post goes with
 * POST /api/v1/statuses. The window stays usable but locked meanwhile.
 */
#include "common.h"
#include "compose.h"
#include "account.h"
#include "api.h"
#include "app.h"
#include "emoji.h"
#include "net.h"
#include "theme.h"

#include <gdk/gdkkeysyms.h>
#include <string.h>

#define MAX_OPTIONS  8
#define AC_DELAY_MS  300
#define AC_LIMIT     6

typedef struct {
    GtkWidget *box, *alt;
    char *path;
} Attachment;

typedef struct {
    GtkWidget *window, *text, *counter, *publish, *message;
    GtkWidget *cw_toggle, *cw_entry;
    GtkWidget *vis_combo, *lang_combo, *sensitive;
    GtkWidget *attach_btn, *media_box;
    GtkWidget *poll_toggle, *poll_box, *poll_opts_box, *poll_add, *poll_dur, *poll_multi;
    GtkWidget *poll_entry[MAX_OPTIONS];
    int poll_n;
    GPtrArray *attachments;          /* Attachment* */
    char *reply_to;                  /* id of the post being answered */
    char *quote_of;                  /* id of the post being quoted */
    InstanceLimits lim;
    gboolean busy;

    /* autocompletion */
    GtkWidget *popup, *popup_view;
    GtkListStore *popup_store;
    guint ac_timer;
    guint ac_gen;
    char *ac_query;
    gboolean ac_tags;
    int ac_start;                    /* char offset where the @word starts */
} Compose;

static Compose *open_compose;        /* only one window at a time */

static const struct { const char *code, *name; } LANGS[] = {
    { "es", "Español" }, { "en", "English" }, { "pt", "Português" },
    { "fr", "Français" }, { "it", "Italiano" }, { "de", "Deutsch" },
    { "ca", "Català" }, { "gl", "Galego" }, { "eu", "Euskara" },
    { "nl", "Nederlands" }, { "eo", "Esperanto" }, { "ja", "日本語" },
};

static const struct { const char *value, *label; } VISIBILITY[] = {
    { "public",   N_("\xf0\x9f\x8c\x90 Public") },
    { "unlisted", N_("\xf0\x9f\x8c\x99 Quiet public") },
    { "private",  N_("\xf0\x9f\x94\x92 Followers only") },
    { "direct",   N_("@ Specific people") },
};

static const struct { int seconds; const char *label; } DURATIONS[] = {
    { 300, N_("5 minutes") }, { 1800, N_("30 minutes") }, { 3600, N_("1 hour") },
    { 21600, N_("6 hours") }, { 86400, N_("1 day") }, { 259200, N_("3 days") },
    { 604800, N_("7 days") },
};

/* ------------------------------------------------------------ helpers */

static char *instance_url(const char *path)
{
    Account *a = app_account();
    return g_strconcat(a ? a->instance : "", path, NULL);
}

static char *text_of(Compose *c)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->text));
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(b, &s, &e);
    return gtk_text_buffer_get_text(b, &s, &e, FALSE);
}

static void show_message(Compose *c, const char *text, gboolean error)
{
    char *m;
    if (!text) {
        gtk_label_set_text(GTK_LABEL(c->message), "");
        return;
    }
    m = g_markup_printf_escaped(error ? "<span foreground=\"#d04040\">%s</span>" : "<i>%s</i>",
                                text);
    gtk_label_set_markup(GTK_LABEL(c->message), m);
    g_free(m);
}

/* A label with color emojis (buttons use it). */
static GtkWidget *emoji_label(const char *text)
{
    GtkWidget *l = gtk_label_new(NULL);
    char *esc = g_markup_escape_text(text, -1);
    char *m = emoji_markup(esc);
    gtk_label_set_markup_with_mnemonic(GTK_LABEL(l), m);
    g_free(m);
    g_free(esc);
    return l;
}

static GtkWidget *emoji_button(const char *text, gboolean toggle)
{
    GtkWidget *b = toggle ? gtk_toggle_button_new() : gtk_button_new();
    gtk_container_add(GTK_CONTAINER(b), emoji_label(text));
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    return b;
}

/* Waits ms milliseconds keeping the GUI alive. */
static gboolean wake(gpointer data)
{
    *(gboolean *)data = TRUE;
    return FALSE;
}

static void wait_ms(guint ms)
{
    gboolean done = FALSE;
    g_timeout_add(ms, wake, &done);
    while (!done)
        g_main_context_iteration(NULL, TRUE);
}

/* -------------------------------------------------------------- counter */

/* Characters as Mastodon counts them: every link is 23, and a mention of
 * another server counts only "@name". */
static int mastodon_length(const char *text)
{
    const char *p = text;
    int n = 0;

    while (*p) {
        const char *q = p;
        if (g_unichar_isspace(g_utf8_get_char(p))) {
            n++;
            p = g_utf8_next_char(p);
            continue;
        }
        while (*q && !g_unichar_isspace(g_utf8_get_char(q)))
            q = g_utf8_next_char(q);
        if (g_str_has_prefix(p, "http://") || g_str_has_prefix(p, "https://")) {
            n += 23;
        } else if (*p == '@') {
            const char *at = memchr(p + 1, '@', (gsize)(q - p - 1));
            n += (int)g_utf8_strlen(p, at ? at - p : q - p);
        } else {
            n += (int)g_utf8_strlen(p, q - p);
        }
        p = q;
    }
    return n;
}

static void update_counter(Compose *c)
{
    char *t = text_of(c);
    int used = mastodon_length(t);
    int left;
    char *m;
    gboolean empty = *g_strstrip(t) == '\0' && c->attachments->len == 0;

    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c->cw_toggle)))
        used += (int)g_utf8_strlen(gtk_entry_get_text(GTK_ENTRY(c->cw_entry)), -1);
    left = c->lim.max_chars - used;
    m = g_strdup_printf(left < 0 ? "<span foreground=\"#d04040\"><b>%d</b></span>" : "%d", left);
    gtk_label_set_markup(GTK_LABEL(c->counter), m);
    gtk_widget_set_sensitive(c->publish, !c->busy && left >= 0 && !empty);
    g_free(m);
    g_free(t);
}

static void instance_loaded(NetResp *r, gpointer data)
{
    Compose *c = data;
    if (open_compose != c)      /* the window was closed meanwhile */
        return;
    if (!r->error) {
        int i;
        api_parse_instance(r->body, &c->lim);
        for (i = 0; i < c->poll_n; i++)
            gtk_entry_set_max_length(GTK_ENTRY(c->poll_entry[i]), c->lim.poll_option_chars);
        update_counter(c);
    }
}

/* ---------------------------------------------------------- attachments */

static void update_media_buttons(Compose *c)
{
    gboolean has_media = c->attachments->len > 0;
    gboolean poll = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c->poll_toggle));

    /* Mastodon does not allow a poll and attachments in the same post */
    gtk_widget_set_sensitive(c->attach_btn, !poll && (int)c->attachments->len < c->lim.max_media);
    gtk_widget_set_sensitive(c->poll_toggle, !has_media);
    if (has_media)
        gtk_widget_show(c->sensitive);
    else
        gtk_widget_hide(c->sensitive);
    update_counter(c);
}

static void attachment_free(gpointer p)
{
    Attachment *a = p;
    g_free(a->path);
    g_free(a);
}

static void remove_attachment(GtkButton *b, gpointer data)
{
    Compose *c = data;
    Attachment *a = g_object_get_data(G_OBJECT(b), "attachment");
    gtk_widget_destroy(a->box);
    g_ptr_array_remove(c->attachments, a);
    update_media_buttons(c);
}

static gboolean is_image(const char *path)
{
    char *low = g_ascii_strdown(path, -1);
    gboolean r = g_str_has_suffix(low, ".jpg") || g_str_has_suffix(low, ".jpeg") ||
                 g_str_has_suffix(low, ".png") || g_str_has_suffix(low, ".gif") ||
                 g_str_has_suffix(low, ".webp");
    g_free(low);
    return r;
}

static void add_attachment(Compose *c, const char *path)
{
    Attachment *a = g_new0(Attachment, 1);
    GtkWidget *top, *thumb, *rm, *name;
    char *base = g_path_get_basename(path);

    a->path = g_strdup(path);
    a->box = gtk_vbox_new(FALSE, 3);
    top = gtk_hbox_new(FALSE, 4);
    if (is_image(path)) {
        GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_scale(path, 96, 72, TRUE, NULL);
        thumb = pb ? gtk_image_new_from_pixbuf(pb) : emoji_label("\xf0\x9f\x96\xbc");
        if (pb)
            g_object_unref(pb);
    } else {
        /* 🎞 or 🎵, big, in the place of the thumbnail */
        char *low = g_ascii_strdown(path, -1);
        gboolean audio = g_str_has_suffix(low, ".mp3") || g_str_has_suffix(low, ".ogg") ||
                         g_str_has_suffix(low, ".oga") || g_str_has_suffix(low, ".opus") ||
                         g_str_has_suffix(low, ".m4a") || g_str_has_suffix(low, ".wav") ||
                         g_str_has_suffix(low, ".flac");
        char *m = emoji_markup(audio ? "<span size=\"xx-large\">\xf0\x9f\x8e\xb5</span>"
                                     : "<span size=\"xx-large\">\xf0\x9f\x8e\x9e</span>");
        thumb = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(thumb), m);
        gtk_widget_set_size_request(thumb, 96, 72);
        g_free(m);
        g_free(low);
    }
    gtk_box_pack_start(GTK_BOX(top), thumb, FALSE, FALSE, 0);
    rm = gtk_button_new_with_label("\xe2\x9c\x95");   /* ✕ */
    gtk_button_set_relief(GTK_BUTTON(rm), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(rm, _("Remove"));
    g_object_set_data(G_OBJECT(rm), "attachment", a);
    g_signal_connect(rm, "clicked", G_CALLBACK(remove_attachment), c);
    gtk_box_pack_start(GTK_BOX(top), rm, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(a->box), top, FALSE, FALSE, 0);

    name = gtk_label_new(base);
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_MIDDLE);
    gtk_misc_set_alignment(GTK_MISC(name), 0, 0.5);
    gtk_widget_set_size_request(name, 120, -1);
    gtk_box_pack_start(GTK_BOX(a->box), name, FALSE, FALSE, 0);
    a->alt = gtk_entry_new();
    gtk_widget_set_size_request(a->alt, 120, -1);
    gtk_widget_set_tooltip_text(a->alt, _("Description for people who cannot see it (alt text)"));
    gtk_entry_set_text(GTK_ENTRY(a->alt), "");
    {
        GtkWidget *l = gtk_label_new(_("Description:"));
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(a->box), l, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(a->box), a->alt, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(c->media_box), a->box, FALSE, FALSE, 0);
    gtk_widget_show_all(a->box);
    g_ptr_array_add(c->attachments, a);
    g_free(base);
    update_media_buttons(c);
}

static void attach_clicked(GtkButton *b, gpointer data)
{
    Compose *c = data;
    GtkWidget *d = gtk_file_chooser_dialog_new(_("Attach files"), GTK_WINDOW(c->window),
                                               GTK_FILE_CHOOSER_ACTION_OPEN,
                                               GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                               GTK_STOCK_OPEN, GTK_RESPONSE_OK, NULL);
    GtkFileFilter *f = gtk_file_filter_new();
    static const char *const pats[] = { "*.jpg", "*.jpeg", "*.png", "*.gif", "*.webp",
                                        "*.mp4", "*.webm", "*.mov", "*.m4v", "*.mp3",
                                        "*.ogg", "*.oga", "*.opus", "*.m4a", "*.wav", "*.flac", NULL };
    int i;
    (void)b;

    gtk_file_filter_set_name(f, _("Pictures, videos and audio"));
    for (i = 0; pats[i]; i++) {
        char *up = g_ascii_strup(pats[i], -1);
        gtk_file_filter_add_pattern(f, pats[i]);
        gtk_file_filter_add_pattern(f, up);
        g_free(up);
    }
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(d), TRUE);
    theme_apply_to(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(d)), *l;
        for (l = files; l; l = l->next) {
            if ((int)c->attachments->len < c->lim.max_media)
                add_attachment(c, l->data);
            g_free(l->data);
        }
        g_slist_free(files);
    }
    gtk_widget_destroy(d);
}

/* ----------------------------------------------------------------- poll */

static void add_option(Compose *c)
{
    GtkWidget *e;
    char *hint;

    if (c->poll_n >= MIN(MAX_OPTIONS, c->lim.poll_max_options))
        return;
    e = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(e), c->lim.poll_option_chars);
    hint = g_strdup_printf(_("Option %d"), c->poll_n + 1);
    gtk_widget_set_tooltip_text(e, hint);
    g_free(hint);
    c->poll_entry[c->poll_n++] = e;
    {
        GtkWidget *row = gtk_hbox_new(FALSE, 6);
        char *num = g_strdup_printf("%d.", c->poll_n);
        GtkWidget *l = gtk_label_new(num);
        g_free(num);
        gtk_widget_set_size_request(l, 22, -1);
        gtk_misc_set_alignment(GTK_MISC(l), 1, 0.5);
        gtk_box_pack_start(GTK_BOX(row), l, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), e, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(c->poll_opts_box), row, FALSE, FALSE, 0);
        gtk_widget_show_all(row);
    }
    gtk_widget_set_sensitive(c->poll_add, c->poll_n < MIN(MAX_OPTIONS, c->lim.poll_max_options));
}

static void add_option_clicked(GtkButton *b, gpointer data)
{
    Compose *c = data;
    (void)b;
    add_option(c);
    gtk_widget_grab_focus(c->poll_entry[c->poll_n - 1]);
}

static void poll_toggled(GtkToggleButton *b, gpointer data)
{
    Compose *c = data;
    if (gtk_toggle_button_get_active(b)) {
        gtk_widget_show(c->poll_box);
        gtk_widget_grab_focus(c->poll_entry[0]);
    } else {
        gtk_widget_hide(c->poll_box);
    }
    update_media_buttons(c);
}

static void cw_toggled(GtkToggleButton *b, gpointer data)
{
    Compose *c = data;
    if (gtk_toggle_button_get_active(b)) {
        gtk_widget_show(c->cw_entry);
        gtk_widget_grab_focus(c->cw_entry);
    } else {
        gtk_widget_hide(c->cw_entry);
    }
    update_counter(c);
}

/* ------------------------------------------------------- autocompletion */

static void popup_hide(Compose *c)
{
    if (c->ac_timer) {
        g_source_remove(c->ac_timer);
        c->ac_timer = 0;
    }
    c->ac_gen++;
    if (c->popup)
        gtk_widget_hide(c->popup);
}

static gboolean popup_visible(Compose *c)
{
    return c->popup && gtk_widget_get_visible(c->popup);
}

static void popup_accept(Compose *c)
{
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(c->popup_view));
    GtkTreeModel *m;
    GtkTreeIter it;
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->text));
    GtkTextIter s, e;
    char *insert;

    if (!gtk_tree_selection_get_selected(sel, &m, &it))
        return;
    gtk_tree_model_get(m, &it, 1, &insert, -1);
    gtk_text_buffer_get_iter_at_mark(b, &e, gtk_text_buffer_get_insert(b));
    gtk_text_buffer_get_iter_at_offset(b, &s, c->ac_start);
    gtk_text_buffer_delete(b, &s, &e);
    gtk_text_buffer_insert(b, &s, insert, -1);
    g_free(insert);
    popup_hide(c);
}

static gboolean popup_clicked(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    Compose *c = data;
    GtkTreePath *path;

    if (gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y,
                                      &path, NULL, NULL, NULL)) {
        gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(w)), path);
        gtk_tree_path_free(path);
        popup_accept(c);
    }
    return TRUE;
}

static void popup_build(Compose *c)
{
    GtkWidget *frame = gtk_frame_new(NULL);
    GtkCellRenderer *r = gtk_cell_renderer_text_new();

    c->popup = gtk_window_new(GTK_WINDOW_POPUP);
    c->popup_store = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);   /* markup, insert */
    c->popup_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(c->popup_store));
    g_object_unref(c->popup_store);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(c->popup_view), FALSE);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(c->popup_view), -1, NULL, r,
                                                "markup", 0, NULL);
    g_signal_connect(c->popup_view, "button-press-event", G_CALLBACK(popup_clicked), c);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_OUT);
    gtk_container_add(GTK_CONTAINER(frame), c->popup_view);
    gtk_container_add(GTK_CONTAINER(c->popup), frame);
    gtk_widget_show_all(frame);
}

static void popup_move(Compose *c, int len)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->text));
    GtkTextIter it;
    GdkRectangle r;
    int wx, wy, ox, oy;

    gtk_text_buffer_get_iter_at_offset(b, &it, c->ac_start);
    gtk_text_view_get_iter_location(GTK_TEXT_VIEW(c->text), &it, &r);
    gtk_text_view_buffer_to_window_coords(GTK_TEXT_VIEW(c->text), GTK_TEXT_WINDOW_TEXT,
                                          r.x, r.y + r.height, &wx, &wy);
    gdk_window_get_origin(gtk_text_view_get_window(GTK_TEXT_VIEW(c->text), GTK_TEXT_WINDOW_TEXT),
                          &ox, &oy);
    gtk_window_move(GTK_WINDOW(c->popup), ox + wx, oy + wy + 2);
    gtk_widget_set_size_request(c->popup, 300, -1);
    (void)len;
}

static void suggestions_loaded(NetResp *r, gpointer data)
{
    Compose *c = open_compose;
    guint gen = GPOINTER_TO_UINT(data);
    GPtrArray *items;
    guint i;

    if (!c || gen != c->ac_gen || r->error)
        return;
    items = api_parse_suggestions(r->body, c->ac_tags);
    if (!items->len) {
        g_ptr_array_unref(items);
        popup_hide(c);
        return;
    }
    if (!c->popup)
        popup_build(c);
    theme_apply_to(c->popup);
    gtk_list_store_clear(c->popup_store);
    for (i = 0; i < items->len; i++) {
        const char *s = g_ptr_array_index(items, i);
        GtkTreeIter it;
        char *markup, *insert;
        if (c->ac_tags) {
            markup = g_markup_printf_escaped("<b>#%s</b>", s);
            insert = g_strdup_printf("#%s ", s);
        } else {
            const char *tab = strchr(s, '\t');
            char *acct = g_strndup(s, tab ? (gsize)(tab - s) : strlen(s));
            const char *dn = tab ? tab + 1 : "";
            char *m = g_markup_printf_escaped("<b>%s</b>  <small>@%s</small>",
                                              *dn ? dn : acct, acct);
            markup = emoji_markup(m);
            g_free(m);
            insert = g_strdup_printf("@%s ", acct);
            g_free(acct);
        }
        gtk_list_store_append(c->popup_store, &it);
        gtk_list_store_set(c->popup_store, &it, 0, markup, 1, insert, -1);
        g_free(markup);
        g_free(insert);
    }
    g_ptr_array_unref(items);
    {
        GtkTreePath *first = gtk_tree_path_new_first();
        gtk_tree_selection_select_path(
            gtk_tree_view_get_selection(GTK_TREE_VIEW(c->popup_view)), first);
        gtk_tree_path_free(first);
    }
    popup_move(c, 0);
    gtk_widget_show(c->popup);
}

static gboolean ac_fire(gpointer data)
{
    Compose *c = data;
    Account *a = app_account();
    char *q, *url;

    c->ac_timer = 0;
    if (!a || !c->ac_query)
        return FALSE;
    q = g_uri_escape_string(c->ac_query, NULL, FALSE);
    url = g_strdup_printf("%s/api/v2/search?q=%s&type=%s&limit=%d&resolve=false",
                          a->instance, q, c->ac_tags ? "hashtags" : "accounts", AC_LIMIT);
    c->ac_gen++;
    net_request("GET", url, a->token, NULL, suggestions_loaded, GUINT_TO_POINTER(c->ac_gen));
    g_free(url);
    g_free(q);
    return FALSE;
}

/* Looks at the word before the cursor: @name or #tag (2 letters or more). */
static void check_autocomplete(Compose *c)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->text));
    GtkTextIter cur, s;
    char *word;
    gunichar first;

    gtk_text_buffer_get_iter_at_mark(b, &cur, gtk_text_buffer_get_insert(b));
    s = cur;
    while (!gtk_text_iter_starts_line(&s)) {
        GtkTextIter prev = s;
        gtk_text_iter_backward_char(&prev);
        if (g_unichar_isspace(gtk_text_iter_get_char(&prev)))
            break;
        s = prev;
    }
    word = gtk_text_buffer_get_text(b, &s, &cur, FALSE);
    first = g_utf8_get_char(word);
    if ((first == '@' || first == '#') && g_utf8_strlen(word, -1) >= 3) {
        /* a remote mention may already have its server: search all of it */
        g_free(c->ac_query);
        c->ac_query = g_strdup(word + 1);
        c->ac_tags = first == '#';
        c->ac_start = gtk_text_iter_get_offset(&s);
        if (c->ac_timer)
            g_source_remove(c->ac_timer);
        c->ac_timer = g_timeout_add(AC_DELAY_MS, ac_fire, c);
    } else {
        popup_hide(c);
    }
    g_free(word);
}

static void text_changed(GtkTextBuffer *b, gpointer data)
{
    Compose *c = data;
    (void)b;
    update_counter(c);
    check_autocomplete(c);
}

static gboolean text_key(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
    Compose *c = data;
    GtkTreeSelection *sel;
    GtkTreeModel *m;
    GtkTreeIter it;
    (void)w;

    if (!popup_visible(c))
        return FALSE;
    sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(c->popup_view));
    switch (ev->keyval) {
    case GDK_Down: case GDK_Up:
        if (gtk_tree_selection_get_selected(sel, &m, &it)) {
            GtkTreePath *p = gtk_tree_model_get_path(m, &it);
            if (ev->keyval == GDK_Down)
                gtk_tree_path_next(p);
            else
                gtk_tree_path_prev(p);
            if (gtk_tree_model_get_iter(m, &it, p))
                gtk_tree_selection_select_iter(sel, &it);
            gtk_tree_path_free(p);
        }
        return TRUE;
    case GDK_Return: case GDK_KP_Enter: case GDK_Tab:
        if (ev->state & GDK_CONTROL_MASK)
            return FALSE;
        popup_accept(c);
        return TRUE;
    case GDK_Escape:
        popup_hide(c);
        return TRUE;
    }
    return FALSE;
}

/* -------------------------------------------------------------- publish */

static void set_busy(Compose *c, gboolean busy)
{
    GList *kids = gtk_container_get_children(GTK_CONTAINER(gtk_bin_get_child(GTK_BIN(c->window))));
    GList *l;
    GdkWindow *win = gtk_widget_get_window(c->window);
    GdkCursor *cur = busy ? gdk_cursor_new(GDK_WATCH) : NULL;

    c->busy = busy;
    for (l = kids; l; l = l->next)
        if (l->data != c->message)
            gtk_widget_set_sensitive(GTK_WIDGET(l->data), !busy);
    g_list_free(kids);
    if (win)
        gdk_window_set_cursor(win, cur);
    if (cur)
        gdk_cursor_unref(cur);
    update_counter(c);
}

/* Uploads one attachment; returns its id or NULL (and sets *err). */
static char *upload(Compose *c, Attachment *a, char **err)
{
    Account *acc = app_account();
    char *url = instance_url("/api/v2/media");
    NetResp *r = net_upload_sync(url, acc->token, a->path, gtk_entry_get_text(GTK_ENTRY(a->alt)));
    char *id = NULL, *media_url = NULL;
    int tries;

    g_free(url);
    if (r->error) {
        *err = api_error_message(r);
        net_resp_free(r);
        return NULL;
    }
    id = api_get_string(r->body, "id");
    media_url = api_get_string(r->body, "url");
    net_resp_free(r);
    /* 202: the server is still processing (videos); wait for it */
    for (tries = 0; id && !media_url && tries < 120; tries++) {
        char *path = g_strdup_printf("/api/v1/media/%s", id);
        wait_ms(1500);
        url = instance_url(path);
        r = net_request_sync("GET", url, acc->token, NULL);
        if (!r->error && r->status == 200)
            media_url = api_get_string(r->body, "url");
        net_resp_free(r);
        g_free(url);
        g_free(path);
        if (!open_compose || open_compose != c)
            break;
    }
    if (id && !media_url) {
        *err = g_strdup(_("The server is still processing the file. Try again in a moment."));
        g_free(id);
        id = NULL;
    }
    g_free(media_url);
    return id;
}

static void publish(Compose *c)
{
    Account *acc = app_account();
    GString *form = g_string_new(NULL);
    char *text, *url, *err = NULL;
    NetResp *r;
    guint i;
    int vis = gtk_combo_box_get_active(GTK_COMBO_BOX(c->vis_combo));
    int lang = gtk_combo_box_get_active(GTK_COMBO_BOX(c->lang_combo));

    if (!acc || c->busy)
        return;
    popup_hide(c);
    set_busy(c, TRUE);
    show_message(c, NULL, FALSE);

    for (i = 0; i < c->attachments->len; i++) {
        char *id, *msg = g_strdup_printf(_("Uploading %u of %u…"), i + 1, c->attachments->len);
        show_message(c, msg, FALSE);
        g_free(msg);
        id = upload(c, g_ptr_array_index(c->attachments, i), &err);
        if (open_compose != c) {          /* closed while uploading */
            g_free(id);
            g_free(err);
            g_string_free(form, TRUE);
            return;
        }
        if (!id) {
            char *m = g_strdup_printf(_("Could not upload the file: %s"), err);
            show_message(c, m, TRUE);
            g_free(m);
            g_free(err);
            g_string_free(form, TRUE);
            set_busy(c, FALSE);
            return;
        }
        net_form_add(form, "media_ids[]", id);
        g_free(id);
    }

    show_message(c, _("Publishing…"), FALSE);
    text = text_of(c);
    net_form_add(form, "status", text);
    g_free(text);
    net_form_add(form, "visibility", VISIBILITY[vis < 0 ? 0 : vis].value);
    if (c->reply_to)
        net_form_add(form, "in_reply_to_id", c->reply_to);
    if (c->quote_of)
        net_form_add(form, "quoted_status_id", c->quote_of);
    if (lang >= 0)
        net_form_add(form, "language", LANGS[lang].code);
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c->cw_toggle)) &&
        *gtk_entry_get_text(GTK_ENTRY(c->cw_entry)))
        net_form_add(form, "spoiler_text", gtk_entry_get_text(GTK_ENTRY(c->cw_entry)));
    if (c->attachments->len && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c->sensitive)))
        net_form_add(form, "sensitive", "true");
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c->poll_toggle))) {
        int n = 0, d = gtk_combo_box_get_active(GTK_COMBO_BOX(c->poll_dur));
        char secs[16];
        for (i = 0; (int)i < c->poll_n; i++) {
            const char *o = gtk_entry_get_text(GTK_ENTRY(c->poll_entry[i]));
            if (*o) {
                net_form_add(form, "poll[options][]", o);
                n++;
            }
        }
        if (n < 2) {
            show_message(c, _("A poll needs at least two options."), TRUE);
            g_string_free(form, TRUE);
            set_busy(c, FALSE);
            return;
        }
        g_snprintf(secs, sizeof secs, "%d", DURATIONS[d < 0 ? 4 : d].seconds);
        net_form_add(form, "poll[expires_in]", secs);
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c->poll_multi)))
            net_form_add(form, "poll[multiple]", "true");
    }

    url = instance_url("/api/v1/statuses");
    r = net_request_sync("POST", url, acc->token, form->str);
    g_free(url);
    g_string_free(form, TRUE);
    if (open_compose != c) {
        net_resp_free(r);
        return;
    }
    if (r->error) {
        char *m = api_error_message(r), *msg = g_strdup_printf(_("Could not publish: %s"), m);
        show_message(c, msg, TRUE);
        g_free(msg);
        g_free(m);
        net_resp_free(r);
        set_busy(c, FALSE);
        return;
    }
    net_resp_free(r);
    gtk_widget_destroy(c->window);
    app_status(_("Published."));
    app_posted();
}

static void publish_clicked(GtkButton *b, gpointer data)
{
    (void)b;
    publish(data);
}

/* ---------------------------------------------------------------- window */

static gboolean has_content(Compose *c)
{
    char *t = text_of(c);
    gboolean r = *g_strstrip(t) || c->attachments->len;
    g_free(t);
    return r;
}

static gboolean confirm_close(Compose *c)
{
    GtkWidget *d;
    int r;

    if (!has_content(c))
        return TRUE;
    d = gtk_message_dialog_new(GTK_WINDOW(c->window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                               GTK_BUTTONS_NONE, _("Discard this post?"));
    gtk_dialog_add_buttons(GTK_DIALOG(d), _("_Keep writing"), GTK_RESPONSE_CANCEL,
                           _("_Discard"), GTK_RESPONSE_OK, NULL);
    theme_apply_to(d);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_OK;
}

static gboolean window_delete(GtkWidget *w, GdkEvent *ev, gpointer data)
{
    (void)w;
    (void)ev;
    return !confirm_close(data);   /* TRUE keeps the window */
}

static gboolean window_key(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
    Compose *c = data;
    if ((ev->keyval == GDK_Return || ev->keyval == GDK_KP_Enter) &&
        (ev->state & GDK_CONTROL_MASK)) {
        if (gtk_widget_get_sensitive(c->publish))
            publish(c);
        return TRUE;
    }
    if (ev->keyval == GDK_Escape && !popup_visible(c)) {
        if (confirm_close(c))
            gtk_widget_destroy(w);
        return TRUE;
    }
    return FALSE;
}

static gboolean window_unfocused(GtkWidget *w, GdkEventFocus *ev, gpointer data)
{
    (void)w;
    (void)ev;
    popup_hide(data);
    return FALSE;
}

static void window_destroyed(GtkWidget *w, gpointer data)
{
    Compose *c = data;
    (void)w;
    popup_hide(c);
    if (c->popup)
        gtk_widget_destroy(c->popup);
    g_ptr_array_unref(c->attachments);
    g_free(c->ac_query);
    g_free(c->reply_to);
    g_free(c->quote_of);
    if (open_compose == c)
        open_compose = NULL;
    g_free(c);
}

static const char *ui_language(void)
{
    static char lang[3];
    if (!lang[0]) {
        const char *l = g_get_language_names()[0];
        if (!l || g_strcmp0(l, "C") == 0 || g_strcmp0(l, "POSIX") == 0)
            l = "en";
        g_strlcpy(lang, l, sizeof lang);
    }
    return lang;
}

static void compose_open(const ComposeReply *reply, gboolean quote)
{
    Account *acc = app_account();
    Compose *c;
    GtkWidget *vbox, *sc, *row, *w;
    GtkTextBuffer *b;
    char *m;
    guint i;

    if (!acc) {
        app_status(_("Log in first (Account → Log in…)."));
        return;
    }
    if (open_compose) {
        gtk_window_present(GTK_WINDOW(open_compose->window));
        return;
    }
    c = g_new0(Compose, 1);
    open_compose = c;
    c->attachments = g_ptr_array_new_with_free_func(attachment_free);
    api_parse_instance(NULL, &c->lim);   /* defaults until the server answers */

    c->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(c->window),
                         quote ? _("Quote") : reply ? _("Reply") : _("New post"));
    gtk_window_set_transient_for(GTK_WINDOW(c->window), app_window());
    gtk_window_set_destroy_with_parent(GTK_WINDOW(c->window), TRUE);
    gtk_window_set_position(GTK_WINDOW(c->window), GTK_WIN_POS_CENTER_ON_PARENT);
    gtk_window_set_default_size(GTK_WINDOW(c->window), 560, 380);
    theme_apply_to(c->window);

    vbox = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 10);
    gtk_container_add(GTK_CONTAINER(c->window), vbox);

    w = gtk_label_new(NULL);
    m = g_markup_printf_escaped(_("<small>Posting as <b>@%s</b></small>"), acc->acct ? acc->acct : "");
    gtk_label_set_markup(GTK_LABEL(w), m);
    g_free(m);
    gtk_misc_set_alignment(GTK_MISC(w), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vbox), w, FALSE, FALSE, 0);

    /* what is being answered */
    if (reply) {
        char *t = g_markup_printf_escaped(quote ? _("\xe2\x9d\x9d Quoting <b>@%s</b>: <i>%s</i>")
                                                : _("↩ Replying to <b>@%s</b>: <i>%s</i>"),
                                          reply->acct ? reply->acct : "",
                                          reply->excerpt ? reply->excerpt : "");
        char *em = emoji_markup(t);
        w = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(w), em);
        gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_END);
        gtk_misc_set_alignment(GTK_MISC(w), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(vbox), w, FALSE, FALSE, 0);
        g_free(em);
        g_free(t);
        if (quote && reply->manual) {
            w = gtk_label_new(NULL);
            m = g_markup_printf_escaped("<small><span foreground=\"%s\">%s</span></small>",
                                        theme_secondary(),
                                        _("The author approves quotes by hand: it will show once accepted."));
            gtk_label_set_markup(GTK_LABEL(w), m);
            g_free(m);
            gtk_misc_set_alignment(GTK_MISC(w), 0, 0.5);
            gtk_box_pack_start(GTK_BOX(vbox), w, FALSE, FALSE, 0);
        }
    }

    /* content warning (hidden until the ⚠ button) */
    c->cw_entry = gtk_entry_new();
    gtk_widget_set_tooltip_text(c->cw_entry, _("Content warning: what readers see before opening the post"));
    gtk_widget_set_no_show_all(c->cw_entry, TRUE);
    gtk_box_pack_start(GTK_BOX(vbox), c->cw_entry, FALSE, FALSE, 0);

    /* the text */
    c->text = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(c->text), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(c->text), 4);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(c->text), 4);
    gtk_text_view_set_pixels_above_lines(GTK_TEXT_VIEW(c->text), 2);
    sc = gtk_scrolled_window_new(NULL, NULL);
    /* AUTOMATIC, not NEVER: with NEVER a GTK2 text view makes the window as
     * wide as its longest line (a long link); wrapped, no bar ever shows. */
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sc), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sc), c->text);
    gtk_widget_set_size_request(sc, -1, 140);
    gtk_box_pack_start(GTK_BOX(vbox), sc, TRUE, TRUE, 0);
    b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->text));
    g_signal_connect(b, "changed", G_CALLBACK(text_changed), c);
    g_signal_connect(c->text, "key-press-event", G_CALLBACK(text_key), c);

    /* attachments */
    c->media_box = gtk_hbox_new(FALSE, 10);
    gtk_box_pack_start(GTK_BOX(vbox), c->media_box, FALSE, FALSE, 0);

    /* poll (hidden until the 📊 button) */
    c->poll_box = gtk_vbox_new(FALSE, 4);
    c->poll_opts_box = gtk_vbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(c->poll_box), c->poll_opts_box, FALSE, FALSE, 0);
    row = gtk_hbox_new(FALSE, 6);
    c->poll_add = gtk_button_new_with_mnemonic(_("_Add option"));
    g_signal_connect(c->poll_add, "clicked", G_CALLBACK(add_option_clicked), c);
    gtk_box_pack_start(GTK_BOX(row), c->poll_add, FALSE, FALSE, 0);
    c->poll_dur = gtk_combo_box_new_text();
    for (i = 0; i < G_N_ELEMENTS(DURATIONS); i++)
        gtk_combo_box_append_text(GTK_COMBO_BOX(c->poll_dur), _(DURATIONS[i].label));
    gtk_combo_box_set_active(GTK_COMBO_BOX(c->poll_dur), 4);   /* 1 day */
    gtk_widget_set_tooltip_text(c->poll_dur, _("How long the poll stays open"));
    gtk_box_pack_start(GTK_BOX(row), c->poll_dur, FALSE, FALSE, 0);
    c->poll_multi = gtk_check_button_new_with_mnemonic(_("_Multiple choice"));
    gtk_box_pack_start(GTK_BOX(row), c->poll_multi, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(c->poll_box), row, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), c->poll_box, FALSE, FALSE, 0);
    add_option(c);
    add_option(c);

    /* the bar: attach, poll, CW, visibility, language ... counter, publish */
    row = gtk_hbox_new(FALSE, 4);
    c->attach_btn = emoji_button(_("\xf0\x9f\x93\x8e _Attach"), FALSE);
    gtk_widget_set_tooltip_text(c->attach_btn, _("Pictures, videos or audio"));
    g_signal_connect(c->attach_btn, "clicked", G_CALLBACK(attach_clicked), c);
    gtk_box_pack_start(GTK_BOX(row), c->attach_btn, FALSE, FALSE, 0);
    c->poll_toggle = emoji_button(_("\xf0\x9f\x93\x8a _Poll"), TRUE);
    g_signal_connect(c->poll_toggle, "toggled", G_CALLBACK(poll_toggled), c);
    gtk_box_pack_start(GTK_BOX(row), c->poll_toggle, FALSE, FALSE, 0);
    c->cw_toggle = emoji_button(_("\xe2\x9a\xa0\xef\xb8\x8f C_W"), TRUE);
    gtk_widget_set_tooltip_text(c->cw_toggle, _("Content warning"));
    g_signal_connect(c->cw_toggle, "toggled", G_CALLBACK(cw_toggled), c);
    g_signal_connect_swapped(c->cw_entry, "changed", G_CALLBACK(update_counter), c);
    gtk_box_pack_start(GTK_BOX(row), c->cw_toggle, FALSE, FALSE, 0);

    c->vis_combo = gtk_combo_box_new_text();
    for (i = 0; i < G_N_ELEMENTS(VISIBILITY); i++)
        gtk_combo_box_append_text(GTK_COMBO_BOX(c->vis_combo), _(VISIBILITY[i].label));
    gtk_combo_box_set_active(GTK_COMBO_BOX(c->vis_combo), 0);
    gtk_widget_set_tooltip_text(c->vis_combo, _("Who can see this post"));
    gtk_box_pack_start(GTK_BOX(row), c->vis_combo, FALSE, FALSE, 0);

    c->lang_combo = gtk_combo_box_new_text();
    for (i = 0; i < G_N_ELEMENTS(LANGS); i++) {
        gtk_combo_box_append_text(GTK_COMBO_BOX(c->lang_combo), LANGS[i].name);
        if (strcmp(LANGS[i].code, ui_language()) == 0)
            gtk_combo_box_set_active(GTK_COMBO_BOX(c->lang_combo), (int)i);
    }
    if (gtk_combo_box_get_active(GTK_COMBO_BOX(c->lang_combo)) < 0)
        gtk_combo_box_set_active(GTK_COMBO_BOX(c->lang_combo), 0);
    gtk_widget_set_tooltip_text(c->lang_combo, _("Language of the post (helps translation)"));
    gtk_box_pack_start(GTK_BOX(row), c->lang_combo, FALSE, FALSE, 0);

    c->publish = gtk_button_new_with_mnemonic(_("_Publish"));
    gtk_widget_set_tooltip_text(c->publish, "Ctrl+Enter");
    g_signal_connect(c->publish, "clicked", G_CALLBACK(publish_clicked), c);
    gtk_box_pack_end(GTK_BOX(row), c->publish, FALSE, FALSE, 0);
    c->counter = gtk_label_new("");
    gtk_widget_set_tooltip_text(c->counter, _("Characters left"));
    gtk_box_pack_end(GTK_BOX(row), c->counter, FALSE, FALSE, 6);
    gtk_box_pack_start(GTK_BOX(vbox), row, FALSE, FALSE, 0);

    c->sensitive = gtk_check_button_new_with_mnemonic(_("Mark media as _sensitive"));
    gtk_widget_set_no_show_all(c->sensitive, TRUE);
    gtk_box_pack_start(GTK_BOX(vbox), c->sensitive, FALSE, FALSE, 0);
    /* a direct child of the window box: it stays readable while busy */
    c->message = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(c->message), 0, 0.5);
    gtk_label_set_line_wrap(GTK_LABEL(c->message), TRUE);
    gtk_box_pack_start(GTK_BOX(vbox), c->message, FALSE, FALSE, 0);

    g_signal_connect(c->window, "delete-event", G_CALLBACK(window_delete), c);
    g_signal_connect(c->window, "key-press-event", G_CALLBACK(window_key), c);
    g_signal_connect(c->window, "focus-out-event", G_CALLBACK(window_unfocused), c);
    g_signal_connect(c->window, "destroy", G_CALLBACK(window_destroyed), c);

    gtk_widget_show_all(c->window);
    gtk_widget_hide(c->poll_box);

    if (reply && quote) {
        c->quote_of = g_strdup(reply->id);
    } else if (reply) {
        /* mentions, the same visibility (or more private) and the CW */
        GtkTextIter end;
        c->reply_to = g_strdup(reply->id);
        if (reply->mentions)
            gtk_text_buffer_set_text(b, reply->mentions, -1);
        gtk_text_buffer_get_end_iter(b, &end);
        gtk_text_buffer_place_cursor(b, &end);
        popup_hide(c);
        for (i = 0; reply->visibility && i < G_N_ELEMENTS(VISIBILITY); i++)
            if (strcmp(VISIBILITY[i].value, reply->visibility) == 0)
                gtk_combo_box_set_active(GTK_COMBO_BOX(c->vis_combo), (int)i);
        if (reply->spoiler && *reply->spoiler) {
            gtk_entry_set_text(GTK_ENTRY(c->cw_entry), reply->spoiler);
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c->cw_toggle), TRUE);
        }
    }
    update_media_buttons(c);
    gtk_widget_grab_focus(c->text);

    /* the server's limits (characters, attachments, poll options) */
    {
        char *url = instance_url("/api/v2/instance");
        net_request("GET", url, acc->token, NULL, instance_loaded, c);
        g_free(url);
    }
}

gboolean compose_is_open(void)
{
    return open_compose != NULL;
}

void compose_show(void)
{
    compose_open(NULL, FALSE);
}

/* A new post that starts with @acct; direct: a private mention. */
void compose_mention(const char *acct, gboolean direct)
{
    Compose *c;
    GtkTextBuffer *b;
    GtkTextIter end;
    char *text;
    guint i;

    if (open_compose) {
        gtk_window_present(GTK_WINDOW(open_compose->window));
        app_status(_("Finish or close the post you are writing first."));
        return;
    }
    compose_open(NULL, FALSE);
    c = open_compose;
    if (!c)
        return;
    b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->text));
    text = g_strdup_printf("@%s ", acct);
    gtk_text_buffer_set_text(b, text, -1);
    g_free(text);
    gtk_text_buffer_get_end_iter(b, &end);
    gtk_text_buffer_place_cursor(b, &end);
    popup_hide(c);
    for (i = 0; direct && i < G_N_ELEMENTS(VISIBILITY); i++)
        if (strcmp(VISIBILITY[i].value, "direct") == 0)
            gtk_combo_box_set_active(GTK_COMBO_BOX(c->vis_combo), (int)i);
    if (direct)
        gtk_window_set_title(GTK_WINDOW(c->window), _("Private mention"));
}

void compose_quote(const ComposeReply *r)
{
    if (open_compose) {
        gtk_window_present(GTK_WINDOW(open_compose->window));
        app_status(_("Finish or close the post you are writing first."));
        return;
    }
    compose_open(r, TRUE);
}

void compose_reply(const ComposeReply *r)
{
    if (open_compose) {
        /* do not lose what is being written: bring it to the front */
        gtk_window_present(GTK_WINDOW(open_compose->window));
        app_status(_("Finish or close the post you are writing first."));
        return;
    }
    compose_open(r, FALSE);
}
