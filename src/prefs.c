/* Elephant - Preferences
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 */
#include "common.h"
#include "prefs.h"
#include "config.h"
#include "theme.h"

#include <string.h>

static GtkWidget *combo(const char *const *items, int active)
{
    GtkWidget *c = gtk_combo_box_new_text();
    int i;
    for (i = 0; items[i]; i++)
        gtk_combo_box_append_text(GTK_COMBO_BOX(c), _(items[i]));
    gtk_combo_box_set_active(GTK_COMBO_BOX(c), active);
    return c;
}

static GtkWidget *spin(int value, int max)
{
    GtkWidget *s = gtk_spin_button_new_with_range(0, max, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s), value);
    return s;
}

/* A bold section title followed by a two-column table of rows. */
static GtkWidget *section(GtkWidget *vbox, const char *title, int rows)
{
    GtkWidget *label = gtk_label_new(NULL);
    GtkWidget *table = gtk_table_new((guint)rows, 2, FALSE);
    GtkWidget *align = gtk_alignment_new(0, 0, 1, 1);
    char *m = g_markup_printf_escaped("<b>%s</b>", title);

    gtk_label_set_markup(GTK_LABEL(label), m);
    g_free(m);
    gtk_misc_set_alignment(GTK_MISC(label), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 0);
    gtk_table_set_row_spacings(GTK_TABLE(table), 6);
    gtk_table_set_col_spacings(GTK_TABLE(table), 12);
    gtk_alignment_set_padding(GTK_ALIGNMENT(align), 0, 6, 12, 0);
    gtk_container_add(GTK_CONTAINER(align), table);
    gtk_box_pack_start(GTK_BOX(vbox), align, FALSE, FALSE, 0);
    return table;
}

static void row(GtkWidget *table, int r, const char *text, GtkWidget *w)
{
    if (text) {
        GtkWidget *l = gtk_label_new_with_mnemonic(text);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        gtk_label_set_mnemonic_widget(GTK_LABEL(l), w);
        gtk_table_attach(GTK_TABLE(table), l, 0, 1, (guint)r, (guint)r + 1,
                         GTK_FILL, GTK_FILL, 0, 0);
        gtk_table_attach(GTK_TABLE(table), w, 1, 2, (guint)r, (guint)r + 1,
                         GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
    } else {
        gtk_table_attach(GTK_TABLE(table), w, 0, 2, (guint)r, (guint)r + 1,
                         GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
    }
}

static void font_sys_toggled(GtkToggleButton *b, gpointer data)
{
    gtk_widget_set_sensitive(GTK_WIDGET(data), !gtk_toggle_button_get_active(b));
}

gboolean prefs_show(GtkWindow *parent)
{
    static const char *const views[] = { N_("Classic: simple, with lines"),
                                         N_("Styled: rounded cards"), NULL };
    static const char *const themes[] = { N_("System"), N_("Light"), N_("Dark"), NULL };
    static const char *const thumbs[] = { N_("Always"), N_("When I click"), N_("Never"), NULL };
    GtkWidget *d, *vbox, *t;
    GtkWidget *view_c, *theme_c, *thumbs_c, *cw_c, *sens_c, *font_b, *font_sys, *fbox;
    GtkWidget *live_c, *notif_s, *refresh_s, *max_s, *browser_e, *player_e;
    gboolean saved = FALSE;

    d = gtk_dialog_new_with_buttons(_("Preferences"), parent,
                                    GTK_DIALOG_MODAL | GTK_DIALOG_NO_SEPARATOR,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_SAVE, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_window_set_resizable(GTK_WINDOW(d), FALSE);
    theme_apply_to(d);
    vbox = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 12);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), vbox,
                       TRUE, TRUE, 0);

    t = section(vbox, _("Look"), 3);
    view_c = combo(views, view_get() == VIEW_CLASSIC ? 0 : 1);
    row(t, 0, _("_Posts:"), view_c);
    theme_c = combo(themes, (int)theme_get());
    row(t, 1, _("_Colors:"), theme_c);
    /* any installed font: monospaced, condensed, serif... and its size */
    fbox = gtk_hbox_new(FALSE, 8);
    font_b = gtk_font_button_new();
    gtk_font_button_set_title(GTK_FONT_BUTTON(font_b), _("Font of the posts"));
    gtk_font_button_set_use_font(GTK_FONT_BUTTON(font_b), TRUE);
    gtk_font_button_set_use_size(GTK_FONT_BUTTON(font_b), FALSE);
    {
        char *sys = NULL;
        g_object_get(gtk_settings_get_default(), "gtk-font-name", &sys, NULL);
        gtk_font_button_set_font_name(GTK_FONT_BUTTON(font_b),
                                      *config.post_font ? config.post_font : (sys ? sys : "Sans 10"));
        g_free(sys);
    }
    font_sys = gtk_check_button_new_with_mnemonic(_("_System font"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(font_sys), !*config.post_font);
    gtk_widget_set_sensitive(font_b, *config.post_font != '\0');
    g_signal_connect(font_sys, "toggled", G_CALLBACK(font_sys_toggled), font_b);
    gtk_box_pack_start(GTK_BOX(fbox), font_b, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(fbox), font_sys, FALSE, FALSE, 0);
    row(t, 2, _("_Font of the posts:"), fbox);

    t = section(vbox, _("Content"), 3);
    thumbs_c = combo(thumbs, (int)config.thumbnails);
    row(t, 0, _("_Load thumbnails:"), thumbs_c);
    cw_c = gtk_check_button_new_with_mnemonic(_("_Open content warnings (CW) by default"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cw_c), config.expand_cw);
    row(t, 1, NULL, cw_c);
    sens_c = gtk_check_button_new_with_mnemonic(_("Show _sensitive media without a click"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sens_c), config.show_sensitive);
    row(t, 2, NULL, sens_c);

    t = section(vbox, _("Updates"), 4);
    live_c = gtk_check_button_new_with_mnemonic(
        _("_Live: new posts arrive by themselves (when the server allows it)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(live_c), config.live);
    row(t, 0, NULL, live_c);
    notif_s = spin(config.focus_seconds, 3600);
    row(t, 1, _("Otherwise, with Elephant _in front, every (seconds):"), notif_s);
    refresh_s = spin(config.idle_minutes, 1440);
    row(t, 2, _("In the _background, every (minutes):"), refresh_s);
    max_s = gtk_spin_button_new_with_range(40, 2000, 10);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(max_s), config.max_posts);
    row(t, 3, _("Posts _kept in each column:"), max_s);

    t = section(vbox, _("Programs"), 2);
    browser_e = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(browser_e), config.browser);
    row(t, 0, _("_Web browser:"), browser_e);
    player_e = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(player_e), config.media_player);
    row(t, 1, _("_Media player:"), player_e);

    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        const char *b = gtk_entry_get_text(GTK_ENTRY(browser_e));
        const char *p = gtk_entry_get_text(GTK_ENTRY(player_e));

        view_set(gtk_combo_box_get_active(GTK_COMBO_BOX(view_c)) == 0 ? VIEW_CLASSIC
                                                                       : VIEW_STYLED);
        theme_set((ThemeKind)gtk_combo_box_get_active(GTK_COMBO_BOX(theme_c)));
        config_set_str(&config.view, view_name(view_get()));
        config_set_str(&config.theme, theme_name(theme_get()));
        config_set_str(&config.post_font,
                       gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(font_sys)) ? ""
                       : gtk_font_button_get_font_name(GTK_FONT_BUTTON(font_b)));
        theme_set_post_font(config.post_font);
        config.thumbnails = (ThumbMode)gtk_combo_box_get_active(GTK_COMBO_BOX(thumbs_c));
        config.expand_cw = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(cw_c));
        config.show_sensitive = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sens_c));
        config.live = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(live_c));
        config.focus_seconds = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(notif_s));
        if (config.focus_seconds > 0 && config.focus_seconds < 10)
            config.focus_seconds = 10;
        config.idle_minutes = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(refresh_s));
        config.max_posts = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(max_s));
        if (*b)
            config_set_str(&config.browser, b);
        if (*p)
            config_set_str(&config.media_player, p);
        config_save();
        saved = TRUE;
    }
    gtk_widget_destroy(d);
    return saved;
}
