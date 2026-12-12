/* Elephant - a lightweight Mastodon client in C/GTK2
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Elephant talks to the Mastodon REST API and draws everything with GTK2
 * widgets. It does not embed a web engine and runs no JavaScript, so it
 * stays fast on old 32-bit machines (Slackware, NetBSD).
 */
#include "common.h"
#include "account.h"
#include "api.h"
#include "app.h"
#include "browse.h"
#include "compose.h"
#include "config.h"
#include "emoji.h"
#include "net.h"
#include "prefs.h"
#include "theme.h"
#include "timeline.h"

#include <gdk/gdkkeysyms.h>
#include <locale.h>
#include <stdarg.h>
#ifdef __GLIBC__
#  include <malloc.h>
#endif

/* The columns Elephant knows, in the order they appear. */
static const struct {
    const char *id, *title, *path;
    TimelineKind kind;
    const char *stream;     /* streaming API path for live updates */
} COLUMNS[] = {
    { "home",          N_("Home"),          "/api/v1/timelines/home",             TIMELINE_STATUSES,
      "/api/v1/streaming/user" },
    { "notifications", N_("Notifications"), "/api/v1/notifications",              TIMELINE_NOTIFICATIONS,
      "/api/v1/streaming/user/notification" },
    { "local",         N_("This server"),   "/api/v1/timelines/public?local=true", TIMELINE_STATUSES,
      "/api/v1/streaming/public/local" },
    { "federated",     N_("Federated"),     "/api/v1/timelines/public",           TIMELINE_STATUSES,
      "/api/v1/streaming/public" },
    { "explore",       N_("Explore"),       "/api/v1/trends/statuses",            TIMELINE_TRENDS,
      NULL },
};
#define N_COLUMNS ((int)G_N_ELEMENTS(COLUMNS))

static GtkWidget *window;
static GtkWidget *statusbar;
static GtkWidget *logout_item;
static GtkWidget *pages;        /* notebook: 0 = not logged in, 1 = deck */
static GtkWidget *no_columns;   /* hint shown when every column is hidden */
static GtkWidget *deck_box;     /* holds only the visible columns */
static Timeline  *columns[N_COLUMNS];
static GPtrArray *accounts;      /* Account*: every logged-in account */
static Account   *account;       /* the one in use (one of accounts) */
static GtkWidget *tabs_box;      /* a tab per account, next to "New post" */
static gboolean   syncing_tabs;  /* ignore "toggled" while we set them */
static GSList    *menus;         /* every menu, to give them the theme */
static GtkWidget *view_items[2]; /* View > Posts: classic, styled */
static GtkWidget *theme_items[3];/* View > Colors: system, light, dark */
static gboolean   syncing_menus; /* ignore "toggled" while we set them */

static gboolean column_visible(int i);

/* ------------------------------------------------------------- helpers */

void elephant_trim_memory(void)
{
#ifdef __GLIBC__
    malloc_trim(0);
#endif
}

GtkWindow *app_window(void)
{
    return GTK_WINDOW(window);
}

Account *app_account(void)
{
    return account;
}

void app_status(const char *fmt, ...)
{
    va_list ap;
    char *msg;

    va_start(ap, fmt);
    msg = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    gtk_statusbar_pop(GTK_STATUSBAR(statusbar), 0);
    gtk_statusbar_push(GTK_STATUSBAR(statusbar), 0, msg);
    g_free(msg);
}

void app_open_link(const char *uri)
{
    GError *err = NULL;
    if (!config_spawn(config.browser, uri, &err)) {
        app_status(_("Could not run \"%s\": %s"), config.browser, err->message);
        g_error_free(err);
    }
}

void app_posted(void)
{
    /* the new post shows up in Home (and in This server, if public) */
    int i;
    for (i = 0; i < N_COLUMNS; i++)
        if (column_visible(i) && COLUMNS[i].kind == TIMELINE_STATUSES)
            timeline_refresh(columns[i]);
}

void app_play_media(const char *uri)
{
    GError *err = NULL;
    if (!config_spawn(config.media_player, uri, &err)) {
        app_status(_("Could not run \"%s\": %s"), config.media_player, err->message);
        g_error_free(err);
    } else {
        app_status(_("Opening in the media player…"));
    }
}

static void update_title(void)
{
    if (account && account->acct && *account->acct) {
        char *t = g_strdup_printf("Elephant \xe2\x80\x94 @%s", account->acct);
        gtk_window_set_title(GTK_WINDOW(window), t);
        g_free(t);
    } else {
        gtk_window_set_title(GTK_WINDOW(window), "Elephant");
    }
    gtk_widget_set_sensitive(logout_item, account != NULL);
}

static void rebuild_tabs(void);

/* ------------------------------------------------------------- actions */

static gboolean column_visible(int i)
{
    return config_has_column(COLUMNS[i].id);
}

/* Hidden columns are taken out of the deck (we keep a reference), so they
 * take no room; shown ones are put back in their place. */
static void place_column(int i, gboolean visible)
{
    GtkWidget *w = timeline_widget(columns[i]);
    GtkWidget *parent = gtk_widget_get_parent(w);
    int pos = 0, j;

    if (visible && !parent) {
        for (j = 0; j < i; j++)
            if (gtk_widget_get_parent(timeline_widget(columns[j])))
                pos++;
        gtk_box_pack_start(GTK_BOX(deck_box), w, TRUE, TRUE, 0);
        gtk_box_reorder_child(GTK_BOX(deck_box), w, pos);
        gtk_widget_show_all(w);
    } else if (!visible && parent) {
        gtk_container_remove(GTK_CONTAINER(deck_box), w);
    }
}

static void update_no_columns_hint(void)
{
    int i;
    for (i = 0; i < N_COLUMNS && !column_visible(i); i++)
        ;
    if (i < N_COLUMNS)
        gtk_widget_hide(no_columns);
    else
        gtk_widget_show(no_columns);
}

/* Connects every visible column to the account; hidden ones are emptied
 * so they use no memory and no network. */
static void update_columns(void)
{
    int i;

    for (i = 0; i < N_COLUMNS; i++) {
        place_column(i, column_visible(i));
        timeline_set_account(columns[i], column_visible(i) ? account : NULL);
    }
    update_no_columns_hint();
    gtk_notebook_set_current_page(GTK_NOTEBOOK(pages), account ? 1 : 0);
}

static void do_refresh(void)
{
    int i;
    for (i = 0; i < N_COLUMNS; i++)
        if (column_visible(i))
            timeline_refresh(columns[i]);
}

static void do_top(void)
{
    int i;
    for (i = 0; i < N_COLUMNS; i++)
        if (column_visible(i))
            timeline_scroll_top(columns[i]);
}

static void column_toggled(GtkCheckMenuItem *item, gpointer data)
{
    int i = GPOINTER_TO_INT(data);
    gboolean on = gtk_check_menu_item_get_active(item);

    if (on == column_visible(i))
        return;
    config_set_column(COLUMNS[i].id, on);
    place_column(i, on);
    timeline_set_account(columns[i], on ? account : NULL);
    update_no_columns_hint();
}

/* Applies theme and post style everywhere: windows, menus and posts
 * (posts are built again, from the server and the picture cache). */
static void apply_look(void)
{
    GSList *l;

    theme_apply_to(window);
    for (l = menus; l; l = l->next)
        theme_apply_to(GTK_WIDGET(l->data));
    syncing_menus = TRUE;
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(view_items[view_get()]), TRUE);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(theme_items[theme_get()]), TRUE);
    syncing_menus = FALSE;
    update_columns();
}

static void view_chosen(GtkCheckMenuItem *item, gpointer data)
{
    if (syncing_menus || !gtk_check_menu_item_get_active(item) ||
        (ViewKind)GPOINTER_TO_INT(data) == view_get())
        return;
    view_set((ViewKind)GPOINTER_TO_INT(data));
    config_set_str(&config.view, view_name(view_get()));
    config_save();
    apply_look();
}

static void theme_chosen(GtkCheckMenuItem *item, gpointer data)
{
    if (syncing_menus || !gtk_check_menu_item_get_active(item) ||
        (ThemeKind)GPOINTER_TO_INT(data) == theme_get())
        return;
    theme_set((ThemeKind)GPOINTER_TO_INT(data));
    config_set_str(&config.theme, theme_name(theme_get()));
    config_save();
    apply_look();
}

static void do_prefs(void)
{
    if (prefs_show(GTK_WINDOW(window)))
        apply_look();
}

/* ------------------------------------------------------------ accounts */

/* Everything on screen belongs to one account: changing it empties the
 * columns and loads them again for the other one. Only the account in use
 * gets memory and network. */
static void switch_to(Account *a)
{
    if (a == account) {
        update_title();
        rebuild_tabs();
        return;
    }
    if (compose_is_open()) {
        /* the post would go out from the wrong account */
        app_status(_("Finish or close the post you are writing first."));
        rebuild_tabs();
        return;
    }
    browse_close();   /* its ids belong to the other server */
    account = a;
    if (a)
        account_set_current(a);
    update_title();
    update_columns();
    rebuild_tabs();
    elephant_trim_memory();
    if (a)
        app_status(_("Now using @%s"), a->acct ? a->acct : "");
}

static void do_login(void)
{
    Account *a;
    guint i;

    if (compose_is_open()) {
        app_status(_("Finish or close the post you are writing first."));
        return;
    }
    a = account_login_dialog(GTK_WINDOW(window));
    if (!a)
        return;
    /* the same account again: keep its place, with the new token */
    for (i = 0; i < accounts->len; i++) {
        Account *old = g_ptr_array_index(accounts, i);
        if (old->acct && a->acct && g_ascii_strcasecmp(old->acct, a->acct) == 0) {
            if (old == account)
                account = NULL;   /* the columns move to the new one below */
            accounts->pdata[i] = a;
            account_free(old);
            break;
        }
    }
    if (i == accounts->len)
        g_ptr_array_add(accounts, a);
    switch_to(a);
}

static void logout(Account *a)
{
    GtkWidget *d;
    int r;

    if (!a)
        return;
    if (a == account && compose_is_open()) {
        app_status(_("Finish or close the post you are writing first."));
        return;
    }
    d = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL,
                               GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                               _("Log out of @%s?"), a->acct ? a->acct : "");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        _("Elephant will forget the access to this account. You can log in again later."));
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           _("_Log out"), GTK_RESPONSE_OK, NULL);
    theme_apply_to(d);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    if (r != GTK_RESPONSE_OK)
        return;
    account_forget(a);
    if (a == account) {
        browse_close();
        /* the columns leave it before it is freed */
        account = NULL;
        update_columns();
    }
    g_ptr_array_remove(accounts, a);   /* frees it */
    switch_to(accounts->len ? g_ptr_array_index(accounts, 0) : NULL);
    app_status(_("Logged out"));
}

static void do_logout(void)
{
    logout(account);
}

/* ---- the tabs ---- */

static void tab_toggled(GtkToggleButton *b, gpointer data)
{
    Account *a = data;

    if (syncing_tabs)
        return;
    if (!gtk_toggle_button_get_active(b) && a == account) {
        /* the current tab stays pressed */
        syncing_tabs = TRUE;
        gtk_toggle_button_set_active(b, TRUE);
        syncing_tabs = FALSE;
        return;
    }
    if (gtk_toggle_button_get_active(b))
        switch_to(a);
}

static void tab_logout(GtkMenuItem *item, gpointer data)
{
    (void)item;
    logout(data);
}

static gboolean tab_pressed(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    Account *a = data;
    GtkWidget *menu, *item;
    char *t;

    (void)w;
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 3)
        return FALSE;
    menu = gtk_menu_new();
    t = g_strdup_printf(_("Log out of @%s…"), a->acct ? a->acct : "");
    item = gtk_menu_item_new_with_label(t);
    g_free(t);
    g_signal_connect(item, "activate", G_CALLBACK(tab_logout), a);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    item = gtk_menu_item_new_with_mnemonic(_("_Add account…"));
    g_signal_connect(item, "activate", G_CALLBACK(do_login), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    theme_apply_to(GTK_MENU(menu)->toplevel);
    gtk_widget_show_all(menu);
    g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev->button, ev->time);
    return TRUE;
}

static void avatar_loaded(GdkPixbuf *pb, gpointer data)
{
    GtkWidget *img = data;
    if (pb && gtk_widget_get_parent(img))
        gtk_image_set_from_pixbuf(GTK_IMAGE(img), pb);
    g_object_unref(img);
}

/* Accounts saved by older versions have no avatar: ask the server once. */
static void credentials_loaded(NetResp *r, gpointer data)
{
    char *acct = data;
    guint i;

    for (i = 0; !r->error && i < accounts->len; i++) {
        Account *a = g_ptr_array_index(accounts, i);
        if (a->acct && strcmp(a->acct, acct) == 0 && !a->avatar) {
            a->avatar = api_get_string(r->body, "avatar_static");
            if (a->avatar) {
                account_save(a, NULL);
                rebuild_tabs();
            }
        }
    }
    g_free(acct);
}

/* "@me" — or "@me@host" when two accounts have the same name. */
static char *tab_name(const Account *a)
{
    char *user = g_strdup(a->acct ? a->acct : "?"), *at = strchr(user, '@');
    gboolean twin = FALSE;
    guint i;

    if (at) {
        *at = '\0';
        for (i = 0; i < accounts->len; i++) {
            const Account *b = g_ptr_array_index(accounts, i);
            if (b != a && b->acct && g_str_has_prefix(b->acct, user) &&
                b->acct[strlen(user)] == '@')
                twin = TRUE;
        }
    }
    {
        char *name = g_strdup_printf("@%s", twin ? a->acct : user);
        g_free(user);
        return name;
    }
}

/* One tab per account, to the right of "New post", and "+" to add one.
 * The pressed tab is the account on screen. */
static void rebuild_tabs(void)
{
    GList *kids = gtk_container_get_children(GTK_CONTAINER(tabs_box)), *l;
    guint i;

    for (l = kids; l; l = l->next)
        gtk_widget_destroy(l->data);
    g_list_free(kids);

    syncing_tabs = TRUE;
    for (i = 0; i < accounts->len; i++) {
        Account *a = g_ptr_array_index(accounts, i);
        GtkWidget *b = gtk_toggle_button_new();
        GtkWidget *hb = gtk_hbox_new(FALSE, 4);
        GtkWidget *img = gtk_image_new_from_stock(GTK_STOCK_ORIENTATION_PORTRAIT,
                                                  GTK_ICON_SIZE_MENU);
        GtkWidget *lbl = gtk_label_new(NULL);
        char *name = tab_name(a), *m, *tip;

        m = g_markup_printf_escaped(a == account ? "<b>%s</b>" : "%s", name);
        gtk_label_set_markup(GTK_LABEL(lbl), m);
        gtk_box_pack_start(GTK_BOX(hb), img, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(hb), lbl, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(b), hb);
        gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_HALF);
        gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(b), a == account);
        tip = i < 9 ? g_strdup_printf(_("@%s (Alt+%u). Right click: log out."), a->acct, i + 1)
                    : g_strdup_printf(_("@%s. Right click: log out."), a->acct);
        gtk_widget_set_tooltip_text(b, tip);
        g_signal_connect(b, "toggled", G_CALLBACK(tab_toggled), a);
        g_signal_connect(b, "button-press-event", G_CALLBACK(tab_pressed), a);
        gtk_box_pack_start(GTK_BOX(tabs_box), b, FALSE, FALSE, 1);
        if (a->avatar)
            net_image(a->avatar, 16, 16, avatar_loaded, g_object_ref(img));
        g_free(tip);
        g_free(m);
        g_free(name);
    }
    syncing_tabs = FALSE;
    {
        GtkWidget *b = gtk_button_new();
        GtkWidget *l2 = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(l2), "<b>+</b>");
        gtk_container_add(GTK_CONTAINER(b), l2);
        gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
        gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
        gtk_widget_set_tooltip_text(b, _("Add another account"));
        g_signal_connect(b, "clicked", G_CALLBACK(do_login), NULL);
        gtk_box_pack_start(GTK_BOX(tabs_box), b, FALSE, FALSE, 1);
    }
    gtk_widget_show_all(tabs_box);
}

/* More frequent refreshes while the window is in front. */
static void window_active(GObject *w, GParamSpec *p, gpointer data)
{
    (void)p;
    (void)data;
    timeline_set_app_focus(gtk_window_is_active(GTK_WINDOW(w)));
}

/* Alt+1 … Alt+9 change account. */
static gboolean window_key(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
    (void)w;
    (void)data;
    if ((ev->state & (GDK_MOD1_MASK | GDK_CONTROL_MASK | GDK_SHIFT_MASK)) == GDK_MOD1_MASK &&
        ev->keyval >= GDK_1 && ev->keyval <= GDK_9) {
        guint i = ev->keyval - GDK_1;
        if (i < accounts->len)
            switch_to(g_ptr_array_index(accounts, i));
        return TRUE;
    }
    return FALSE;
}

static void do_about(void)
{
    const char *authors[] = { "Santiago Roland Alvarez (@asterismo)", NULL };
    gtk_show_about_dialog(GTK_WINDOW(window),
        "program-name", "Elephant",
        "version", ELEPHANT_VERSION,
        "comments", _("A lightweight Mastodon client for old computers.\n"
                      "Written in C with GTK2, without a web engine."),
        "copyright", "Copyright \xc2\xa9 2026 Santiago Roland Alvarez (@asterismo)",
        "website", "https://github.com/asterismo/elephant",
        "website-label", "github.com/asterismo/elephant",
        "license", _("Elephant is free software under the GNU General Public License, "
                     "version 3 or later.\n\nThe logo is licensed under CC BY-SA 4.0."),
        "wrap-license", TRUE,
        "logo-icon-name", "elephant-logo",
        "authors", authors,
        NULL);
}

static void do_compose(void)
{
    compose_show();
}

static void do_quit(void)
{
    gtk_main_quit();
}

/* ---------------------------------------------------------------- window */

static GtkWidget *menu_item(GtkWidget *menu, const char *stock, const char *label,
                            GCallback cb, GtkAccelGroup *accel, guint key,
                            GdkModifierType mods)
{
    GtkWidget *item;

    if (stock) {
        item = gtk_image_menu_item_new_with_mnemonic(label);
        gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(item),
            gtk_image_new_from_stock(stock, GTK_ICON_SIZE_MENU));
    } else {
        item = gtk_menu_item_new_with_mnemonic(label);
    }
    g_signal_connect(item, "activate", cb, NULL);
    if (key)
        gtk_widget_add_accelerator(item, "activate", accel, key, mods, GTK_ACCEL_VISIBLE);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    return item;
}

static GtkWidget *submenu(GtkWidget *bar, const char *label)
{
    GtkWidget *top = gtk_menu_item_new_with_mnemonic(label);
    GtkWidget *menu = gtk_menu_new();
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), menu);
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), top);
    menus = g_slist_prepend(menus, menu);
    return menu;
}

/* A submenu of radio items; fills items[] and returns the submenu. */
static void radio_submenu(GtkWidget *menu, const char *label, const char *const *names,
                          int n, int active, GtkWidget **items, GCallback cb)
{
    GtkWidget *sub = submenu(menu, label);
    GSList *group = NULL;
    int i;

    for (i = 0; i < n; i++) {
        items[i] = gtk_radio_menu_item_new_with_mnemonic(group, _(names[i]));
        group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(items[i]));
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(items[i]), i == active);
        g_signal_connect(items[i], "toggled", cb, GINT_TO_POINTER(i));
        gtk_menu_shell_append(GTK_MENU_SHELL(sub), items[i]);
    }
}

static GtkWidget *build_login_page(void)
{
    GtkWidget *align = gtk_alignment_new(0.5, 0.4, 0, 0);
    GtkWidget *vbox = gtk_vbox_new(FALSE, 12);
    GtkWidget *label = gtk_label_new(NULL);
    GtkWidget *btn = gtk_button_new_with_mnemonic(_("_Log in…"));
    GtkWidget *balign = gtk_alignment_new(0.5, 0.5, 0, 0);

    gtk_label_set_markup(GTK_LABEL(label),
        _("<big><b>Elephant</b></big>\n\nYou are not logged in."));
    gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
    gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 0);
    g_signal_connect(btn, "clicked", G_CALLBACK(do_login), NULL);
    gtk_container_add(GTK_CONTAINER(balign), btn);
    gtk_box_pack_start(GTK_BOX(vbox), balign, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(align), vbox);
    return align;
}

/* The columns side by side; if they do not fit, the deck scrolls sideways. */
static GtkWidget *build_deck(void)
{
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *hbox = gtk_hbox_new(TRUE, 4);
    int i;

    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_container_set_border_width(GTK_CONTAINER(hbox), 4);
    deck_box = hbox;
    for (i = 0; i < N_COLUMNS; i++) {
        columns[i] = timeline_new(_(COLUMNS[i].title), COLUMNS[i].path, COLUMNS[i].kind);
        timeline_set_stream(columns[i], COLUMNS[i].stream);
        /* The deck does not own the columns: they live while Elephant runs. */
        g_object_ref_sink(timeline_widget(columns[i]));
    }
    no_columns = gtk_label_new(_("No column is visible. Choose them in the View menu."));
    gtk_box_pack_start(GTK_BOX(hbox), no_columns, TRUE, TRUE, 0);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(scroll), hbox);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(scroll))),
                                 GTK_SHADOW_NONE);
    return scroll;
}

static void build_window(void)
{
    GtkAccelGroup *accel = gtk_accel_group_new();
    GtkWidget *vbox, *bar, *menu, *top, *post_btn;
    GdkScreen *scr = gdk_screen_get_default();
    int i, shown = 0, w, h;

    for (i = 0; i < N_COLUMNS; i++)
        if (column_visible(i))
            shown++;
    /* Room for the visible columns, but never bigger than the screen. */
    w = MIN(MAX(shown, 1) * 340 + 16, gdk_screen_get_width(scr) - 40);
    h = MIN(820, gdk_screen_get_height(scr) - 60);
    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_default_size(GTK_WINDOW(window), MAX(w, 400), h);
    gtk_window_set_icon_name(GTK_WINDOW(window), "elephant");
    gtk_window_add_accel_group(GTK_WINDOW(window), accel);
    g_signal_connect(window, "destroy", G_CALLBACK(do_quit), NULL);

    vbox = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(window), vbox);

    bar = gtk_menu_bar_new();
    menu = submenu(bar, _("_File"));
    menu_item(menu, NULL, _("_New post…"), G_CALLBACK(do_compose),
              accel, GDK_n, GDK_CONTROL_MASK);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    menu_item(menu, GTK_STOCK_REFRESH, _("_Refresh"), G_CALLBACK(do_refresh),
              accel, GDK_F5, 0);
    menu_item(menu, GTK_STOCK_GOTO_TOP, _("Go to _top"), G_CALLBACK(do_top),
              accel, GDK_Home, GDK_CONTROL_MASK);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    menu_item(menu, GTK_STOCK_QUIT, _("_Quit"), G_CALLBACK(do_quit),
              accel, GDK_q, GDK_CONTROL_MASK);
    menu = submenu(bar, _("_Edit"));
    menu_item(menu, GTK_STOCK_PREFERENCES, _("_Preferences…"), G_CALLBACK(do_prefs),
              accel, GDK_comma, GDK_CONTROL_MASK);
    menu = submenu(bar, _("_View"));
    for (i = 0; i < N_COLUMNS; i++) {
        GtkWidget *item = gtk_check_menu_item_new_with_label(_(COLUMNS[i].title));
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), column_visible(i));
        g_signal_connect(item, "toggled", G_CALLBACK(column_toggled), GINT_TO_POINTER(i));
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    }
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    {
        static const char *const views[] = { N_("_Classic"), N_("_Styled") };
        static const char *const themes[] = { N_("S_ystem"), N_("_Light"), N_("_Dark") };
        radio_submenu(menu, _("_Posts"), views, 2, (int)view_get(), view_items,
                      G_CALLBACK(view_chosen));
        radio_submenu(menu, _("C_olors"), themes, 3, (int)theme_get(), theme_items,
                      G_CALLBACK(theme_chosen));
    }
    menu = submenu(bar, _("_Account"));
    menu_item(menu, NULL, _("_Add account…"), G_CALLBACK(do_login), accel, 0, 0);
    logout_item = menu_item(menu, NULL, _("Log _out of this account"), G_CALLBACK(do_logout),
                            accel, 0, 0);
    menu = submenu(bar, _("_Help"));
    menu_item(menu, GTK_STOCK_ABOUT, _("_About"), G_CALLBACK(do_about), accel, 0, 0);

    /* No toolbar: Refresh and Top are on every column. The menu and the
     * "New post" button share one row, so the columns get the height. */
    top = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), bar, TRUE, TRUE, 0);
    post_btn = gtk_button_new();
    {
        GtkWidget *l = gtk_label_new(NULL);
        char *m = emoji_markup(_("\xe2\x9c\x8f\xef\xb8\x8f New post"));
        gtk_label_set_markup(GTK_LABEL(l), m);
        g_free(m);
        gtk_container_add(GTK_CONTAINER(post_btn), l);
    }
    gtk_button_set_relief(GTK_BUTTON(post_btn), GTK_RELIEF_HALF);
    gtk_button_set_focus_on_click(GTK_BUTTON(post_btn), FALSE);
    gtk_widget_set_tooltip_text(post_btn, _("Write a new post (Ctrl+N)"));
    g_signal_connect(post_btn, "clicked", G_CALLBACK(do_compose), NULL);
    gtk_box_pack_start(GTK_BOX(top), post_btn, FALSE, FALSE, 2);
    tabs_box = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(top), tabs_box, FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(vbox), top, FALSE, FALSE, 0);
    g_signal_connect(window, "key-press-event", G_CALLBACK(window_key), NULL);
    g_signal_connect(window, "notify::is-active", G_CALLBACK(window_active), NULL);

    pages = gtk_notebook_new();
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(pages), FALSE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(pages), FALSE);
    gtk_notebook_append_page(GTK_NOTEBOOK(pages), build_login_page(), NULL);
    gtk_notebook_append_page(GTK_NOTEBOOK(pages), build_deck(), NULL);
    gtk_box_pack_start(GTK_BOX(vbox), pages, TRUE, TRUE, 0);

    statusbar = gtk_statusbar_new();
    gtk_box_pack_start(GTK_BOX(vbox), statusbar, FALSE, FALSE, 0);
    {
        /* the refresh countdown, quiet, at the right of the messages */
        GtkWidget *cd = gtk_label_new("");
        gtk_misc_set_padding(GTK_MISC(cd), 8, 0);
        gtk_box_pack_end(GTK_BOX(statusbar), cd, FALSE, FALSE, 0);
        gtk_widget_set_sensitive(cd, FALSE);   /* drawn in the theme's grey */
        timeline_set_countdown_label(cd);
    }
}

int main(int argc, char **argv)
{
#ifdef __GLIBC__
    /* Fewer malloc arenas: less memory held by the worker threads. */
    mallopt(M_ARENA_MAX, 2);
    /* Decoding a photo needs a big temporary buffer. With a fixed mmap
     * threshold those buffers go back to the system when freed; by default
     * glibc raises the threshold and keeps them in the heap for good. */
    mallopt(M_MMAP_THRESHOLD, 128 * 1024);
#endif
    setlocale(LC_ALL, "");
#ifdef ENABLE_NLS
    bindtextdomain("elephant", LOCALEDIR);
    bind_textdomain_codeset("elephant", "UTF-8");
    textdomain("elephant");
#endif
#if !GLIB_CHECK_VERSION(2, 32, 0)
    g_thread_init(NULL);
#endif
    emoji_init();   /* before GTK opens any font */
    gtk_init(&argc, &argv);
    g_set_application_name("Elephant");
    /* Run from the source folder, before installing: use its icons. */
    if (g_file_test("data/icons/hicolor", G_FILE_TEST_IS_DIR))
        gtk_icon_theme_append_search_path(gtk_icon_theme_get_default(), "data/icons");
    gtk_window_set_default_icon_name("elephant");

    config_load();
    theme_init();
    theme_set(theme_from_name(config.theme));
    view_set(view_from_name(config.view));
    if (*config.post_font)
        theme_set_post_font(config.post_font);
    net_init();
    build_window();
    theme_apply_to(window);
    {
        GSList *l;
        for (l = menus; l; l = l->next)
            theme_apply_to(GTK_WIDGET(l->data));
    }

    {
        int cur;
        guint i;
        accounts = account_load_all(&cur);
        account = cur >= 0 ? g_ptr_array_index(accounts, cur) : NULL;
        for (i = 0; i < accounts->len; i++) {
            Account *a = g_ptr_array_index(accounts, i);
            if (!a->avatar && a->acct) {
                char *url = g_strconcat(a->instance, "/api/v1/accounts/verify_credentials", NULL);
                net_request("GET", url, a->token, NULL, credentials_loaded, g_strdup(a->acct));
                g_free(url);
            }
        }
    }
    update_title();
    rebuild_tabs();
    gtk_widget_show_all(window);
    /* Also decides which columns and which page are visible. */
    update_columns();
    if (!account)
        app_status(_("Welcome to Elephant. Log in to see your timeline."));

    gtk_main();
    g_ptr_array_free(accounts, TRUE);
    return 0;
}
