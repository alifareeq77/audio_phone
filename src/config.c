#include "config.h"

#include <stdio.h>

void
app_config_set_defaults (AppConfig *cfg)
{
    g_return_if_fail (cfg != NULL);

    g_strlcpy (cfg->display_name, "Big Headphones", sizeof cfg->display_name);
    cfg->saved_device_address[0] = '\0';
    cfg->auto_reconnect = TRUE;
    cfg->discoverable_timeout = 300;
}

char *
app_config_path (void)
{
    return g_build_filename (g_get_user_config_dir (), APP_ID, "settings.ini", NULL);
}

gboolean
app_config_load (AppConfig *cfg)
{
    GKeyFile *keyfile;
    char *path;
    GError *error = NULL;

    g_return_val_if_fail (cfg != NULL, FALSE);

    app_config_set_defaults (cfg);
    path = app_config_path ();
    keyfile = g_key_file_new ();

    if (!g_key_file_load_from_file (keyfile, path, G_KEY_FILE_NONE, &error)) {
        g_key_file_free (keyfile);
        g_free (path);
        g_clear_error (&error);
        return FALSE;
    }

    {
        char *name = g_key_file_get_string (keyfile, "general", "display_name", NULL);
        if (name && *name)
            g_strlcpy (cfg->display_name, name, sizeof cfg->display_name);
        g_free (name);
    }

    {
        char *addr = g_key_file_get_string (keyfile, "general", "saved_device_address", NULL);
        if (addr) {
            g_strlcpy (cfg->saved_device_address, addr, sizeof cfg->saved_device_address);
            g_free (addr);
        }
    }

    cfg->auto_reconnect = g_key_file_get_boolean (keyfile, "general", "auto_reconnect", NULL);
    if (!g_key_file_has_key (keyfile, "general", "auto_reconnect", NULL))
        cfg->auto_reconnect = TRUE;
    cfg->discoverable_timeout = (guint) g_key_file_get_integer (keyfile, "general",
                                                                "discoverable_timeout", NULL);
    if (cfg->discoverable_timeout == 0)
        cfg->discoverable_timeout = 300;

    g_key_file_free (keyfile);
    g_free (path);
    return TRUE;
}

gboolean
app_config_save (const AppConfig *cfg)
{
    GKeyFile *keyfile;
    char *path;
    char *dir;
    GError *error = NULL;

    g_return_val_if_fail (cfg != NULL, FALSE);

    keyfile = g_key_file_new ();
    g_key_file_set_string (keyfile, "general", "display_name", cfg->display_name);
    g_key_file_set_string (keyfile, "general", "saved_device_address", cfg->saved_device_address);
    g_key_file_set_boolean (keyfile, "general", "auto_reconnect", cfg->auto_reconnect);
    g_key_file_set_integer (keyfile, "general", "discoverable_timeout", (gint) cfg->discoverable_timeout);

    path = app_config_path ();
    dir = g_path_get_dirname (path);
    g_mkdir_with_parents (dir, 0755);

    if (!g_key_file_save_to_file (keyfile, path, &error)) {
        g_warning ("Failed to save config: %s", error->message);
        g_clear_error (&error);
        g_free (dir);
        g_free (path);
        g_key_file_free (keyfile);
        return FALSE;
    }

    g_key_file_free (keyfile);
    g_free (dir);
    g_free (path);
    return TRUE;
}
