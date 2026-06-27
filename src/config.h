#ifndef PHONE_AUDIO_CONFIG_H
#define PHONE_AUDIO_CONFIG_H

#include <glib.h>

#define APP_ID "com.phoneaudio.BigHeadphones"

typedef struct {
    char     display_name[128];
    char     saved_device_address[32];
    gboolean auto_reconnect;
    guint    discoverable_timeout;
} AppConfig;

void     app_config_set_defaults (AppConfig *cfg);
gboolean app_config_load         (AppConfig *cfg);
gboolean app_config_save         (const AppConfig *cfg);
char    *app_config_path         (void);

#endif
