#ifndef PHONE_AUDIO_AUDIO_H
#define PHONE_AUDIO_AUDIO_H

#include <glib.h>

typedef void (*AudioStreamCallback) (gboolean streaming, gpointer user_data);

typedef struct _AudioMonitor AudioMonitor;

AudioMonitor *audio_monitor_new       (AudioStreamCallback callback, gpointer user_data);
void          audio_monitor_free      (AudioMonitor *mon);
void          audio_monitor_start     (AudioMonitor *mon);
void          audio_monitor_stop      (AudioMonitor *mon);
void          audio_monitor_set_watch (AudioMonitor *mon, const char *address);
double        audio_monitor_get_volume (AudioMonitor *mon);
void          audio_monitor_set_volume (AudioMonitor *mon, double level);
char         *audio_monitor_get_sink_name (AudioMonitor *mon);

#endif
