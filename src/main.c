#include <adwaita.h>

#include "config.h"
#include "window.h"

static void
on_activate (AdwApplication *app, gpointer user_data)
{
    AdwApplicationWindow *window;
    (void) user_data;

    window = phone_audio_window_new (app);
    gtk_window_present (GTK_WINDOW (window));
}

int
main (int argc, char *argv[])
{
    AdwApplication *app;
    int status;

    adw_init ();

    app = adw_application_new (APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect (app, "activate", G_CALLBACK (on_activate), NULL);

    status = g_application_run (G_APPLICATION (app), argc, argv);
    g_object_unref (app);
    return status;
}
