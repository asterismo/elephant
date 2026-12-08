/* Elephant - the logged-in account and the OAuth login. */
#ifndef ELEPHANT_ACCOUNT_H
#define ELEPHANT_ACCOUNT_H

#include <gtk/gtk.h>

typedef struct {
    char *instance;       /* base URL, e.g. https://mastodon.social */
    char *client_id;
    char *client_secret;
    char *token;
    char *acct;           /* user@host */
} Account;

Account *account_load(void);
gboolean account_save(const Account *a, GError **err);
void     account_forget(Account *a);   /* revokes the token and deletes the file */
void     account_free(Account *a);

/* Normalizes what the user typed ("mastodon.social", "@me@host",
 * "https://host/") into a base URL. Returns NULL if it is empty. */
char *account_normalize_instance(const char *typed);

/* The three OAuth steps, usable without GUI (they block while keeping the
 * main loop running). Return FALSE and set *err (a message) on failure. */
gboolean auth_register_app(Account *a, char **err);
char    *auth_authorize_url(const Account *a);
gboolean auth_get_token(Account *a, const char *code, char **err);
gboolean auth_verify(Account *a, char **err);

/* Shows the login dialog. Returns the new, saved account or NULL. */
Account *account_login_dialog(GtkWindow *parent);

#endif
