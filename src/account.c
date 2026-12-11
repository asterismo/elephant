/* Elephant - account and OAuth login
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Login uses OAuth 2 with an out-of-band code: Elephant registers itself
 * on the server, the user authorizes it in a browser and pastes the code.
 * The password never goes through Elephant. The token is stored in
 * ~/.config/elephant/accounts.ini (one group per account) with mode 0600.
 */
#include "common.h"
#include "account.h"
#include "api.h"
#include "config.h"
#include "net.h"
#include "theme.h"

#include <glib/gstdio.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#define REDIRECT_URI "urn:ietf:wg:oauth:2.0:oob"
#define SCOPES       "read write follow"

static char *store_path(const char *name)
{
    return g_build_filename(g_get_user_config_dir(), "elephant", name, NULL);
}

void account_free(Account *a)
{
    if (!a)
        return;
    g_free(a->instance);
    g_free(a->client_id);
    g_free(a->client_secret);
    if (a->token) {
        memset(a->token, 0, strlen(a->token));
        g_free(a->token);
    }
    g_free(a->acct);
    g_free(a->avatar);
    g_free(a->streaming);
    g_free(a);
}

/* The group of an account in accounts.ini: its user@host. */
static const char *group_of(const Account *a)
{
    return a->acct && *a->acct ? a->acct : a->instance;
}

static Account *read_group(GKeyFile *kf, const char *g)
{
    Account *a = g_new0(Account, 1);
    a->instance = g_key_file_get_string(kf, g, "instance", NULL);
    a->client_id = g_key_file_get_string(kf, g, "client_id", NULL);
    a->client_secret = g_key_file_get_string(kf, g, "client_secret", NULL);
    a->token = g_key_file_get_string(kf, g, "token", NULL);
    a->acct = g_key_file_get_string(kf, g, "acct", NULL);
    a->avatar = g_key_file_get_string(kf, g, "avatar", NULL);
    if (a->avatar && !*a->avatar) {
        g_free(a->avatar);
        a->avatar = NULL;
    }
    if (!a->instance || !a->token || !*a->token) {
        account_free(a);
        return NULL;
    }
    return a;
}

static void write_group(GKeyFile *kf, const Account *a)
{
    const char *g = group_of(a);
    g_key_file_set_string(kf, g, "instance", a->instance);
    g_key_file_set_string(kf, g, "client_id", a->client_id ? a->client_id : "");
    g_key_file_set_string(kf, g, "client_secret", a->client_secret ? a->client_secret : "");
    g_key_file_set_string(kf, g, "token", a->token);
    g_key_file_set_string(kf, g, "acct", a->acct ? a->acct : "");
    g_key_file_set_string(kf, g, "avatar", a->avatar ? a->avatar : "");
}

/* Writes accounts.ini, created 0600 from the start: the tokens are never
 * world-readable. */
static gboolean write_store(GKeyFile *kf, GError **err)
{
    char *path = store_path("accounts.ini");
    char *dir = g_path_get_dirname(path);
    char *tmp = g_strconcat(path, ".tmp", NULL);
    gsize len;
    char *data = g_key_file_to_data(kf, &len, NULL);
    gboolean ok = FALSE;
    int fd;

    g_mkdir_with_parents(dir, 0700);
    fd = g_open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) {
        ok = write(fd, data, len) == (ssize_t)len;
        ok = (close(fd) == 0) && ok;
        if (ok)
            ok = g_rename(tmp, path) == 0;
        if (!ok)
            g_unlink(tmp);
    }
    if (!ok)
        g_set_error(err, G_FILE_ERROR, G_FILE_ERROR_FAILED, _("Could not save %s"), path);
    memset(data, 0, len);
    g_free(data);
    g_free(tmp);
    g_free(dir);
    g_free(path);
    return ok;
}

/* Opens accounts.ini. Versions up to 0.1.5 kept one account in
 * account.ini: it is moved here the first time. */
static GKeyFile *open_store(void)
{
    char *path = store_path("accounts.ini");
    GKeyFile *kf = g_key_file_new();

    if (!g_key_file_load_from_file(kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL)) {
        char *old_path = store_path("account.ini");
        GKeyFile *old = g_key_file_new();
        g_key_file_free(kf);
        kf = g_key_file_new();
        if (g_key_file_load_from_file(old, old_path, G_KEY_FILE_NONE, NULL)) {
            Account *a = read_group(old, "account");
            if (a) {
                write_group(kf, a);
                g_key_file_set_string(kf, "elephant", "current", group_of(a));
                if (write_store(kf, NULL))
                    g_unlink(old_path);
                account_free(a);
            }
        }
        g_key_file_free(old);
        g_free(old_path);
    }
    g_free(path);
    return kf;
}

GPtrArray *account_load_all(int *current)
{
    GKeyFile *kf = open_store();
    GPtrArray *list = g_ptr_array_new_with_free_func((GDestroyNotify)account_free);
    char *cur = g_key_file_get_string(kf, "elephant", "current", NULL);
    char **groups = g_key_file_get_groups(kf, NULL);
    int i;

    *current = -1;
    for (i = 0; groups && groups[i]; i++) {
        Account *a;
        if (strcmp(groups[i], "elephant") == 0)
            continue;
        a = read_group(kf, groups[i]);
        if (!a)
            continue;
        if (cur && strcmp(cur, groups[i]) == 0)
            *current = (int)list->len;
        g_ptr_array_add(list, a);
    }
    if (*current < 0 && list->len)
        *current = 0;
    g_strfreev(groups);
    g_free(cur);
    g_key_file_free(kf);
    return list;
}

Account *account_load(void)
{
    int cur;
    GPtrArray *list = account_load_all(&cur);
    Account *a = NULL;

    if (cur >= 0) {
        a = g_ptr_array_index(list, cur);
        list->pdata[cur] = NULL;   /* keep it out of the free */
    }
    g_ptr_array_free(list, TRUE);
    return a;
}

gboolean account_save(const Account *a, GError **err)
{
    GKeyFile *kf = open_store();
    gboolean ok;

    write_group(kf, a);
    ok = write_store(kf, err);
    g_key_file_free(kf);
    return ok;
}

void account_set_current(const Account *a)
{
    GKeyFile *kf = open_store();
    g_key_file_set_string(kf, "elephant", "current", group_of(a));
    write_store(kf, NULL);
    g_key_file_free(kf);
}

void account_forget(Account *a)
{
    GKeyFile *kf;

    /* Ask the server to revoke the token; we do not wait for the answer. */
    if (a && a->token && a->client_id) {
        GString *form = g_string_new(NULL);
        char *url = g_strconcat(a->instance, "/oauth/revoke", NULL);
        net_form_add(form, "client_id", a->client_id);
        net_form_add(form, "client_secret", a->client_secret);
        net_form_add(form, "token", a->token);
        net_request("POST", url, NULL, form->str, NULL, NULL);
        g_free(url);
        g_string_free(form, TRUE);
    }
    if (!a)
        return;
    kf = open_store();
    g_key_file_remove_group(kf, group_of(a), NULL);
    write_store(kf, NULL);
    g_key_file_free(kf);
}

char *account_normalize_instance(const char *typed)
{
    char *s = g_strstrip(g_strdup(typed ? typed : ""));
    char *r, *at;
    gsize n;

    /* "@user@host" or "user@host" -> host */
    at = strrchr(s, '@');
    if (at && !strstr(s, "://")) {
        char *h = g_strdup(at + 1);
        g_free(s);
        s = h;
    }
    n = strlen(s);
    while (n && s[n - 1] == '/')
        s[--n] = '\0';
    if (n == 0) {
        g_free(s);
        return NULL;
    }
    if (strstr(s, "://"))
        r = g_ascii_strdown(s, -1);
    else {
        char *low = g_ascii_strdown(s, -1);
        r = g_strconcat("https://", low, NULL);
        g_free(low);
    }
    g_free(s);
    return r;
}

static char *instance_host(const char *instance)
{
    const char *p = strstr(instance, "://");
    return g_strdup(p ? p + 3 : instance);
}

/* ------------------------------------------------------------ OAuth */

gboolean auth_register_app(Account *a, char **err)
{
    GString *form = g_string_new(NULL);
    char *url = g_strconcat(a->instance, "/api/v1/apps", NULL);
    NetResp *r;
    gboolean ok = FALSE;

    net_form_add(form, "client_name", "Elephant");
    net_form_add(form, "redirect_uris", REDIRECT_URI);
    net_form_add(form, "scopes", SCOPES);
    net_form_add(form, "website", "https://github.com/asterismo/elephant");
    r = net_request_sync("POST", url, NULL, form->str);

    if (!r->error) {
        g_free(a->client_id);
        g_free(a->client_secret);
        a->client_id = api_get_string(r->body, "client_id");
        a->client_secret = api_get_string(r->body, "client_secret");
        ok = a->client_id && a->client_secret;
        if (!ok)
            *err = g_strdup(_("This does not look like a Mastodon server"));
    } else {
        *err = api_error_message(r);
    }
    net_resp_free(r);
    g_free(url);
    g_string_free(form, TRUE);
    return ok;
}

char *auth_authorize_url(const Account *a)
{
    char *id = g_uri_escape_string(a->client_id, NULL, FALSE);
    char *redir = g_uri_escape_string(REDIRECT_URI, NULL, FALSE);
    char *scope = g_uri_escape_string(SCOPES, NULL, FALSE);
    char *url = g_strdup_printf("%s/oauth/authorize?client_id=%s&redirect_uri=%s"
                                "&response_type=code&scope=%s",
                                a->instance, id, redir, scope);
    g_free(id);
    g_free(redir);
    g_free(scope);
    return url;
}

gboolean auth_get_token(Account *a, const char *code, char **err)
{
    GString *form = g_string_new(NULL);
    char *url = g_strconcat(a->instance, "/oauth/token", NULL);
    NetResp *r;
    gboolean ok = FALSE;

    net_form_add(form, "grant_type", "authorization_code");
    net_form_add(form, "code", code);
    net_form_add(form, "client_id", a->client_id);
    net_form_add(form, "client_secret", a->client_secret);
    net_form_add(form, "redirect_uri", REDIRECT_URI);
    net_form_add(form, "scope", SCOPES);
    r = net_request_sync("POST", url, NULL, form->str);

    if (!r->error) {
        g_free(a->token);
        a->token = api_get_string(r->body, "access_token");
        ok = a->token != NULL;
        if (!ok)
            *err = g_strdup(_("The server did not give an access token"));
    } else if (r->status == 400 || r->status == 401) {
        *err = g_strdup(_("The code is not valid. Copy it again from the browser."));
    } else {
        *err = api_error_message(r);
    }
    net_resp_free(r);
    g_free(url);
    g_string_free(form, TRUE);
    return ok;
}

gboolean auth_verify(Account *a, char **err)
{
    char *url = g_strconcat(a->instance, "/api/v1/accounts/verify_credentials", NULL);
    NetResp *r = net_request_sync("GET", url, a->token, NULL);
    gboolean ok = FALSE;

    if (!r->error) {
        char *user = api_get_string(r->body, "acct");
        if (user) {
            char *host = instance_host(a->instance);
            g_free(a->acct);
            a->acct = strchr(user, '@') ? g_strdup(user)
                                        : g_strdup_printf("%s@%s", user, host);
            g_free(host);
            g_free(user);
            g_free(a->avatar);
            a->avatar = api_get_string(r->body, "avatar_static");
            ok = TRUE;
        } else {
            *err = g_strdup(_("The server sent an unexpected answer"));
        }
    } else {
        *err = api_error_message(r);
    }
    net_resp_free(r);
    g_free(url);
    return ok;
}

/* ------------------------------------------------------------ dialog */

typedef struct {
    GtkWidget *dialog, *notebook, *next_btn;
    GtkWidget *instance_entry, *url_entry, *code_entry;
    GtkWidget *message;
} Login;

static void show_message(Login *l, const char *text, gboolean error)
{
    char *m;
    if (!text) {
        gtk_label_set_text(GTK_LABEL(l->message), "");
        return;
    }
    m = g_markup_printf_escaped(error ? "<span foreground=\"#b00000\">%s</span>"
                                      : "<i>%s</i>", text);
    gtk_label_set_markup(GTK_LABEL(l->message), m);
    g_free(m);
}

static void set_busy(Login *l, gboolean busy)
{
    GdkCursor *cur = busy ? gdk_cursor_new(GDK_WATCH) : NULL;

    gtk_widget_set_sensitive(l->notebook, !busy);
    gtk_widget_set_sensitive(gtk_dialog_get_action_area(GTK_DIALOG(l->dialog)), !busy);
    if (gtk_widget_get_window(l->dialog))
        gdk_window_set_cursor(gtk_widget_get_window(l->dialog), cur);
    if (cur)
        gdk_cursor_unref(cur);
    if (busy)
        show_message(l, _("Contacting the server…"), FALSE);
}

static void open_url_clicked(GtkButton *b, gpointer data)
{
    Login *l = data;
    GError *err = NULL;
    (void)b;
    if (!config_spawn(config.browser, gtk_entry_get_text(GTK_ENTRY(l->url_entry)), &err)) {
        show_message(l, _("Could not open the browser. Copy the address by hand."), TRUE);
        g_error_free(err);
    }
}

static GtkWidget *bold_label(const char *text)
{
    GtkWidget *w = gtk_label_new(NULL);
    char *m = g_markup_printf_escaped("<b>%s</b>", text);
    gtk_label_set_markup(GTK_LABEL(w), m);
    gtk_misc_set_alignment(GTK_MISC(w), 0, 0.5);
    g_free(m);
    return w;
}

static GtkWidget *left_label(const char *text, gboolean wrap)
{
    GtkWidget *w = gtk_label_new(text);
    gtk_misc_set_alignment(GTK_MISC(w), 0, 0.5);
    if (wrap) {
        gtk_label_set_line_wrap(GTK_LABEL(w), TRUE);
        gtk_widget_set_size_request(w, 380, -1);
    }
    return w;
}

Account *account_login_dialog(GtkWindow *parent)
{
    Login l;
    GtkWidget *page, *hbox, *btn, *w, *content;
    Account *a = g_new0(Account, 1);
    gboolean done = FALSE;

    memset(&l, 0, sizeof l);
    l.dialog = gtk_dialog_new_with_buttons(_("Log in"), parent,
                                           GTK_DIALOG_MODAL | GTK_DIALOG_NO_SEPARATOR,
                                           GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, NULL);
    l.next_btn = gtk_dialog_add_button(GTK_DIALOG(l.dialog), _("_Next"), GTK_RESPONSE_OK);
    gtk_dialog_set_default_response(GTK_DIALOG(l.dialog), GTK_RESPONSE_OK);
    gtk_window_set_resizable(GTK_WINDOW(l.dialog), FALSE);
    theme_apply_to(l.dialog);
    content = gtk_dialog_get_content_area(GTK_DIALOG(l.dialog));

    l.notebook = gtk_notebook_new();
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(l.notebook), FALSE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(l.notebook), FALSE);

    /* Page 1: server */
    page = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(page), 12);
    gtk_box_pack_start(GTK_BOX(page), bold_label(_("Log in to your server")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), left_label(_("Server address:"), FALSE), FALSE, FALSE, 0);
    l.instance_entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(l.instance_entry), "mastodon.social");
    gtk_entry_set_activates_default(GTK_ENTRY(l.instance_entry), TRUE);
    gtk_box_pack_start(GTK_BOX(page), l.instance_entry, FALSE, FALSE, 0);
    w = left_label(NULL, FALSE);
    gtk_label_set_markup(GTK_LABEL(w),
        _("<small>For example: mastodon.social, or your full address @you@server</small>"));
    gtk_box_pack_start(GTK_BOX(page), w, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(l.notebook), page, NULL);

    /* Page 2: code */
    page = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(page), 12);
    gtk_box_pack_start(GTK_BOX(page), bold_label(_("Authorize Elephant")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), left_label(
        _("Open this address in your browser, log in, authorize Elephant "
          "and paste here the code the page shows you."), TRUE), FALSE, FALSE, 0);
    hbox = gtk_hbox_new(FALSE, 6);
    l.url_entry = gtk_entry_new();
    gtk_editable_set_editable(GTK_EDITABLE(l.url_entry), FALSE);
    gtk_box_pack_start(GTK_BOX(hbox), l.url_entry, TRUE, TRUE, 0);
    btn = gtk_button_new_with_mnemonic(_("_Open in browser"));
    g_signal_connect(btn, "clicked", G_CALLBACK(open_url_clicked), &l);
    gtk_box_pack_start(GTK_BOX(hbox), btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), hbox, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), left_label(_("Authorization code:"), FALSE), FALSE, FALSE, 6);
    l.code_entry = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(l.code_entry), TRUE);
    gtk_box_pack_start(GTK_BOX(page), l.code_entry, FALSE, FALSE, 0);
    gtk_notebook_append_page(GTK_NOTEBOOK(l.notebook), page, NULL);

    gtk_box_pack_start(GTK_BOX(content), l.notebook, TRUE, TRUE, 0);
    l.message = left_label(NULL, TRUE);
    gtk_misc_set_padding(GTK_MISC(l.message), 12, 0);
    gtk_box_pack_start(GTK_BOX(content), l.message, FALSE, FALSE, 6);
    gtk_widget_show_all(l.dialog);

    while (!done) {
        int resp = gtk_dialog_run(GTK_DIALOG(l.dialog));
        int page_no = gtk_notebook_get_current_page(GTK_NOTEBOOK(l.notebook));
        char *err = NULL;

        if (resp != GTK_RESPONSE_OK) {
            account_free(a);
            a = NULL;
            break;
        }
        if (page_no == 0) {
            char *inst = account_normalize_instance(
                gtk_entry_get_text(GTK_ENTRY(l.instance_entry)));
            if (!inst) {
                show_message(&l, _("Type the address of your server."), TRUE);
                continue;
            }
            g_free(a->instance);
            a->instance = inst;
            set_busy(&l, TRUE);
            if (auth_register_app(a, &err)) {
                char *url = auth_authorize_url(a);
                gtk_entry_set_text(GTK_ENTRY(l.url_entry), url);
                gtk_notebook_set_current_page(GTK_NOTEBOOK(l.notebook), 1);
                gtk_button_set_label(GTK_BUTTON(l.next_btn), _("_Log in"));
                set_busy(&l, FALSE);
                show_message(&l, NULL, FALSE);
                /* Opening the browser right away saves a click. */
                if (!config_spawn(config.browser, url, NULL))
                    show_message(&l, _("Could not open the browser. "
                                       "Copy the address by hand."), TRUE);
                gtk_widget_grab_focus(l.code_entry);
                g_free(url);
            } else {
                set_busy(&l, FALSE);
                show_message(&l, err, TRUE);
            }
        } else {
            char *code = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(l.code_entry))));
            GError *gerr = NULL;
            if (!*code) {
                show_message(&l, _("Paste the authorization code."), TRUE);
                g_free(code);
                continue;
            }
            set_busy(&l, TRUE);
            if (auth_get_token(a, code, &err) && auth_verify(a, &err)) {
                if (account_save(a, &gerr))
                    done = TRUE;
                else {
                    err = g_strdup(gerr->message);
                    g_error_free(gerr);
                }
            }
            set_busy(&l, FALSE);
            if (!done)
                show_message(&l, err, TRUE);
            g_free(code);
        }
        g_free(err);
    }
    gtk_widget_destroy(l.dialog);
    return a;
}
