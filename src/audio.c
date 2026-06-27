#include "audio.h"

#include <gio/gio.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

struct _AudioMonitor {
    AudioStreamCallback callback;
    gpointer            user_data;
    guint               poll_id;
    gboolean            streaming;
    char                watched_address[32];
};

static char *
run_command (const char *const *argv)
{
    GSubprocess *proc;
    GError *error = NULL;
    char *output = NULL;

    proc = g_subprocess_newv (argv,
                              G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                              &error);
    if (!proc) {
        g_clear_error (&error);
        return NULL;
    }

    if (!g_subprocess_communicate_utf8 (proc, NULL, NULL, &output, NULL, &error)) {
        g_clear_error (&error);
        g_object_unref (proc);
        return NULL;
    }

    g_object_unref (proc);
    return output;
}

static char *
normalize_address (const char *address)
{
    GString *out;
    const char *p;

    if (!address || !*address)
        return g_strdup ("");

    out = g_string_new ("");
    for (p = address; *p; p++) {
        if (*p == '-' || *p == '_')
            g_string_append_c (out, ':');
        else
            g_string_append_c (out, (char) g_ascii_toupper (*p));
    }
    return g_string_free (out, FALSE);
}

static gboolean
line_has_address (const char *line, const char *address)
{
    char compact[32];
    char lower_line[512];
    int i, j;

    if (!address || !*address)
        return TRUE;

    g_strlcpy (lower_line, line, sizeof lower_line);
    for (i = 0; lower_line[i]; i++)
        lower_line[i] = (char) g_ascii_tolower (lower_line[i]);

    j = 0;
    for (i = 0; address[i] && j < (int) sizeof compact - 1; i++) {
        if (address[i] == ':')
            compact[j++] = '_';
        else
            compact[j++] = (char) g_ascii_tolower (address[i]);
    }
    compact[j] = '\0';

    return strstr (lower_line, compact) != NULL || strstr (lower_line, address) != NULL;
}

static gboolean
detect_stream (AudioMonitor *mon, gboolean *streaming_out)
{
    const char *argv[] = {"wpctl", "status", NULL};
    char *text;
    char **lines;
    gboolean in_streams = FALSE;
    gboolean found = FALSE;
    gboolean active = FALSE;

    *streaming_out = FALSE;

    text = run_command (argv);
    if (!text)
        return FALSE;

    lines = g_strsplit (text, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char *line = lines[i];
        char lower[512];

        g_strlcpy (lower, line, sizeof lower);
        for (int k = 0; lower[k]; k++)
            lower[k] = (char) g_ascii_tolower (lower[k]);

        if (strstr (lower, "bluez_input.") || strstr (lower, "bluez source")) {
            if (line_has_address (line, mon->watched_address)) {
                found = TRUE;
                active = in_streams;
            }
        }

        if (strstr (line, "Streams:"))
            in_streams = TRUE;
        else if (in_streams && (strstr (line, "Filters:") || strstr (line, "Video")))
            in_streams = FALSE;
        else if (in_streams && found && line_has_address (line, mon->watched_address))
            active = TRUE;
    }

    g_strfreev (lines);
    g_free (text);

    if (found)
        *streaming_out = active;
    return found;
}

static gboolean
poll_cb (gpointer user_data)
{
    AudioMonitor *mon = user_data;
    gboolean streaming = FALSE;
    gboolean found;

    found = detect_stream (mon, &streaming);
    if (!found)
        streaming = FALSE;

    if (streaming != mon->streaming) {
        mon->streaming = streaming;
        if (mon->callback)
            mon->callback (streaming, mon->user_data);
    }

    return G_SOURCE_CONTINUE;
}

AudioMonitor *
audio_monitor_new (AudioStreamCallback callback, gpointer user_data)
{
    AudioMonitor *mon = g_new0 (AudioMonitor, 1);
    mon->callback = callback;
    mon->user_data = user_data;
    return mon;
}

void
audio_monitor_free (AudioMonitor *mon)
{
    if (!mon)
        return;
    audio_monitor_stop (mon);
    g_free (mon);
}

void
audio_monitor_start (AudioMonitor *mon)
{
    g_return_if_fail (mon != NULL);
    if (mon->poll_id)
        return;
    mon->poll_id = g_timeout_add (400, poll_cb, mon);
}

void
audio_monitor_stop (AudioMonitor *mon)
{
    g_return_if_fail (mon != NULL);
    if (mon->poll_id) {
        g_source_remove (mon->poll_id);
        mon->poll_id = 0;
    }
}

void
audio_monitor_set_watch (AudioMonitor *mon, const char *address)
{
    char *norm;

    g_return_if_fail (mon != NULL);
    norm = normalize_address (address);
    g_strlcpy (mon->watched_address, norm, sizeof mon->watched_address);
    g_free (norm);
}

double
audio_monitor_get_volume (AudioMonitor *mon)
{
    const char *argv[] = {"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@", NULL};
    char *out;
    double value = 0.5;

    (void) mon;
    out = run_command (argv);
    if (!out)
        return value;

    if (strstr (out, "MUTED"))
        value = 0.0;
    else if (sscanf (out, "Volume: %lf", &value) != 1)
        value = 0.5;

    g_free (out);
    if (value < 0.0)
        value = 0.0;
    if (value > 1.5)
        value = 1.5;
    return value;
}

void
audio_monitor_set_volume (AudioMonitor *mon, double level)
{
    char level_buf[32];
    const char *argv[4];

    (void) mon;
    if (level < 0.0)
        level = 0.0;
    if (level > 1.5)
        level = 1.5;

    g_snprintf (level_buf, sizeof level_buf, "%.2f", level);
    argv[0] = "wpctl";
    argv[1] = "set-volume";
    argv[2] = "@DEFAULT_AUDIO_SINK@";
    argv[3] = level_buf;
    g_free (run_command (argv));
}

char *
audio_monitor_get_sink_name (AudioMonitor *mon)
{
    const char *argv[] = {"wpctl", "status", NULL};
    char *text;
    char **lines;
    gboolean in_sinks = FALSE;

    (void) mon;
    text = run_command (argv);
    if (!text)
        return g_strdup ("Default speakers");

    lines = g_strsplit (text, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char *line = lines[i];
        char *dot;

        if (strstr (line, "Sinks:")) {
            in_sinks = TRUE;
            continue;
        }
        if (in_sinks) {
            if (strstr (line, "Sources:"))
                break;
            if (line[0] == ' ' && (strstr (line, "*") || strstr (line, ". "))) {
                dot = strchr (line, '.');
                if (dot) {
                    char *name = g_strdup (dot + 1);
                    g_strstrip (name);
                    g_strfreev (lines);
                    g_free (text);
                    return name;
                }
            }
        }
    }

    g_strfreev (lines);
    g_free (text);
    return g_strdup ("Default speakers");
}
