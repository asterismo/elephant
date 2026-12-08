/* Elephant - picture viewer
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * The picture is decoded already scaled to the screen in a worker thread,
 * so a 4000 px photo never sits full size in memory.
 */
#include "common.h"
#include "viewer.h"
#include "app.h"
#include "net.h"
#include "theme.h"

#include <gdk/gdkkeysyms.h>

typedef struct {
    GtkWidget *window, *image, *status;
    char *url;
    int refs;   /* one for the window, one for the pending download */
} Viewer;

static void viewer_unref(Viewer *v)
{
    if (--v->refs == 0) {
        g_free(v->url);
        g_free(v);
    }
}

static void viewer_destroyed(GtkWidget *w, gpointer data)
{
    Viewer *v = data;
    (void)w;
    v->window = NULL;   /* the download may still arrive later */
    viewer_unref(v);
}

static void image_loaded(GdkPixbuf *pb, gpointer data)
{
    Viewer *v = data;

    if (v->window) {
        if (pb) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(v->image), pb);
            gtk_widget_hide(v->status);
            app_status("%s", "");
        } else {
            gtk_label_set_text(GTK_LABEL(v->status), _("Could not load the picture."));
        }
        /* Shown only now, so it is placed with its final size. */
        gtk_widget_show(v->window);
    }
    viewer_unref(v);
}

static gboolean key_pressed(GtkWidget *w, GdkEventKey *ev, gpointer data)
{
    (void)data;
    if (ev->keyval == GDK_Escape) {
        gtk_widget_destroy(w);
        return TRUE;
    }
    return FALSE;
}

static gboolean image_clicked(GtkWidget *w, GdkEventButton *ev, gpointer data)
{
    Viewer *v = data;
    (void)w;
    if (ev->button == 1 && v->window)
        gtk_widget_destroy(v->window);
    return TRUE;
}

static void open_clicked(GtkButton *b, gpointer data)
{
    Viewer *v = data;
    (void)b;
    app_open_link(v->url);
}

void viewer_show(const char *url, const char *alt_text)
{
    Viewer *v = g_new0(Viewer, 1);
    GdkScreen *scr = gtk_window_get_screen(app_window());
    int max_w = gdk_screen_get_width(scr) * 9 / 10;
    int max_h = gdk_screen_get_height(scr) * 8 / 10;
    GtkWidget *vbox, *ebox, *bbox, *btn;

    v->url = g_strdup(url);
    v->refs = 2;
    v->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(v->window), _("Picture"));
    gtk_window_set_transient_for(GTK_WINDOW(v->window), app_window());
    gtk_window_set_destroy_with_parent(GTK_WINDOW(v->window), TRUE);
    gtk_window_set_position(GTK_WINDOW(v->window), GTK_WIN_POS_CENTER_ON_PARENT);
    theme_apply_to(v->window);

    vbox = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 6);
    gtk_container_add(GTK_CONTAINER(v->window), vbox);

    v->status = gtk_label_new(NULL);
    gtk_widget_set_size_request(v->status, 320, 120);
    gtk_box_pack_start(GTK_BOX(vbox), v->status, TRUE, TRUE, 0);

    ebox = gtk_event_box_new();
    v->image = gtk_image_new();
    gtk_container_add(GTK_CONTAINER(ebox), v->image);
    gtk_widget_set_tooltip_text(ebox, _("Click or press Esc to close"));
    g_signal_connect(ebox, "button-press-event", G_CALLBACK(image_clicked), v);
    gtk_box_pack_start(GTK_BOX(vbox), ebox, TRUE, TRUE, 0);

    if (alt_text && *alt_text) {
        GtkWidget *alt = gtk_label_new(alt_text);
        gtk_label_set_line_wrap(GTK_LABEL(alt), TRUE);
        gtk_label_set_selectable(GTK_LABEL(alt), TRUE);
        gtk_widget_set_size_request(alt, MIN(max_w, 600), -1);
        gtk_box_pack_start(GTK_BOX(vbox), alt, FALSE, FALSE, 0);
    }

    bbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bbox), 6);
    btn = gtk_button_new_with_mnemonic(_("_Open in browser"));
    g_signal_connect(btn, "clicked", G_CALLBACK(open_clicked), v);
    gtk_container_add(GTK_CONTAINER(bbox), btn);
    btn = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect_swapped(btn, "clicked", G_CALLBACK(gtk_widget_destroy), v->window);
    gtk_container_add(GTK_CONTAINER(bbox), btn);
    gtk_box_pack_start(GTK_BOX(vbox), bbox, FALSE, FALSE, 0);

    g_signal_connect(v->window, "key-press-event", G_CALLBACK(key_pressed), NULL);
    g_signal_connect(v->window, "destroy", G_CALLBACK(viewer_destroyed), v);
    gtk_widget_show_all(vbox);
    app_status(_("Loading the picture…"));

    net_image(url, max_w, max_h, image_loaded, v);
}
