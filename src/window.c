#include "window.h"

#include "audio.h"
#include "bluetooth.h"
#include "config.h"

struct _PhoneAudioWindow {
    AdwApplicationWindow  parent_instance;

    AppConfig               cfg;
    BluetoothManager       *bt;
    AudioMonitor           *audio;

    GtkWidget              *status_icon;
    GtkWidget              *spinner;
    GtkWidget              *status_badge;
    GtkWidget              *status_title;
    GtkWidget              *status_subtitle;
    GtkWidget              *device_chip;
    GtkWidget              *device_label;
    GtkWidget              *volume_group;
    GtkWidget              *volume_scale;
    GtkWidget              *discoverable_row;
    GtkWidget              *auto_reconnect_row;
    GtkWidget              *name_row;
    GtkWidget              *disconnect_btn;
    GtkWidget              *pair_btn;

    gboolean                updating_volume;
};

G_DEFINE_FINAL_TYPE (PhoneAudioWindow, phone_audio_window, ADW_TYPE_APPLICATION_WINDOW)

static void on_bt_error (const char *message, gpointer user_data);
static void on_pairing_request (const char *device_name, guint32 passkey, gpointer user_data);
static void on_pair_clicked (GtkButton *button, gpointer user_data);
static void update_status_ui (PhoneAudioWindow *self, ConnState state, const BtDevice *device);

static void
on_bt_state (ConnState state, const BtDevice *device, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    update_status_ui (self, state, device);
}

static void
on_bt_error (const char *message, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    AdwDialog *dialog;

    dialog = adw_alert_dialog_new ("Bluetooth error", message);
    adw_alert_dialog_add_response (ADW_ALERT_DIALOG (dialog), "ok", "OK");
    adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (dialog), "ok", ADW_RESPONSE_SUGGESTED);
    adw_dialog_present (dialog, GTK_WIDGET (self));
}

static void
on_pairing_request (const char *device_name, guint32 passkey, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    AdwDialog *dialog;
    char *body;

    if (passkey > 0) {
        body = g_strdup_printf (
            "Confirm this code matches on \"%s\":\n\n%06u\n\n"
            "Tap Pair on your iPhone when prompted.",
            device_name ? device_name : "your iPhone", passkey);
    } else {
        body = g_strdup_printf (
            "On your iPhone, open Settings → Bluetooth and tap \"%s\".\n\n"
            "When a pairing dialog appears on either device, confirm it within 30 seconds.",
            self->cfg.display_name);
    }

    dialog = adw_alert_dialog_new ("Pair your iPhone", body);
    adw_alert_dialog_add_response (ADW_ALERT_DIALOG (dialog), "ok", "OK");
    adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (dialog), "ok", ADW_RESPONSE_SUGGESTED);
    adw_dialog_present (dialog, GTK_WIDGET (self));
    g_free (body);
}

static void
on_pair_clicked (GtkButton *button, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    char *address;

    (void) button;
    if (!self->bt)
        return;

    address = self->cfg.saved_device_address[0] ?
              g_strdup (self->cfg.saved_device_address) :
              bluetooth_manager_get_saved_address (self->bt);

    if (!address || !*address) {
        on_pairing_request (NULL, 0, user_data);
        g_free (address);
        return;
    }

    bluetooth_manager_pair_address (self->bt, address);
    g_free (address);
}

static void
on_stream_changed (gboolean streaming, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    if (self->bt)
        bluetooth_manager_set_streaming (self->bt, streaming);
}

static void
set_status_icon (PhoneAudioWindow *self, ConnState state)
{
    const char *icon_name = "audio-headphones-symbolic";
    const char *badge = "";

    gtk_widget_remove_css_class (self->status_icon, "status-waiting");
    gtk_widget_remove_css_class (self->status_icon, "status-connected");
    gtk_widget_remove_css_class (self->status_icon, "status-streaming");

    switch (state) {
    case CONN_STATE_OFF:
        icon_name = "audio-headphones-symbolic";
        badge = "Inactive";
        break;
    case CONN_STATE_WAITING:
        icon_name = "bluetooth-symbolic";
        badge = "Discoverable";
        gtk_widget_add_css_class (self->status_icon, "status-waiting");
        break;
    case CONN_STATE_CONNECTING:
        icon_name = "bluetooth-acquiring-symbolic";
        badge = "Linking…";
        break;
    case CONN_STATE_CONNECTED:
        icon_name = "audio-headphones-symbolic";
        badge = "Linked";
        gtk_widget_add_css_class (self->status_icon, "status-connected");
        break;
    case CONN_STATE_STREAMING:
        icon_name = "media-playback-start-symbolic";
        badge = "Now playing";
        gtk_widget_add_css_class (self->status_icon, "status-streaming");
        break;
    }

    gtk_image_set_from_icon_name (GTK_IMAGE (self->status_icon), icon_name);
    gtk_label_set_text (GTK_LABEL (self->status_badge), badge);
    gtk_widget_set_visible (self->spinner, state == CONN_STATE_CONNECTING);
    gtk_widget_set_visible (self->status_icon, state != CONN_STATE_CONNECTING);
}

static void
update_status_ui (PhoneAudioWindow *self, ConnState state, const BtDevice *device)
{
    const char *title = "";
    const char *subtitle = "";

    switch (state) {
    case CONN_STATE_OFF:
        title = "Bluetooth off";
        subtitle = "Start the app to listen for your iPhone";
        break;
    case CONN_STATE_WAITING:
        title = "Waiting for iPhone";
        subtitle = "Tap \"Pair iPhone\" below, then confirm on your iPhone within 30 seconds";
        break;
    case CONN_STATE_CONNECTING:
        title = "Connecting…";
        subtitle = "Establishing Bluetooth link";
        break;
    case CONN_STATE_CONNECTED:
        title = "Connected";
        subtitle = "Play music on your iPhone — audio will stream here";
        break;
    case CONN_STATE_STREAMING:
        title = "Streaming audio";
        subtitle = "Your iPhone is playing through this PC";
        break;
    }

    set_status_icon (self, state);
    gtk_label_set_text (GTK_LABEL (self->status_title), title);
    gtk_label_set_text (GTK_LABEL (self->status_subtitle), subtitle);

    if (device && device->connected) {
        gtk_widget_set_visible (self->device_chip, TRUE);
        gtk_label_set_text (GTK_LABEL (self->device_label), device->name);
        gtk_widget_set_sensitive (self->disconnect_btn, TRUE);
        audio_monitor_set_watch (self->audio, device->address);
        g_strlcpy (self->cfg.saved_device_address, device->address,
                   sizeof self->cfg.saved_device_address);
        app_config_save (&self->cfg);
    } else {
        gtk_widget_set_visible (self->device_chip, FALSE);
        gtk_widget_set_sensitive (self->disconnect_btn, FALSE);
    }

    if (state == CONN_STATE_WAITING)
        adw_switch_row_set_active (ADW_SWITCH_ROW (self->discoverable_row), TRUE);
}

static void
refresh_sink_description (PhoneAudioWindow *self)
{
    char *name = audio_monitor_get_sink_name (self->audio);
    adw_preferences_group_set_description (ADW_PREFERENCES_GROUP (self->volume_group), name);
    g_free (name);
}

static void
on_volume_changed (GtkRange *range, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    if (self->updating_volume)
        return;
    audio_monitor_set_volume (self->audio, gtk_range_get_value (range));
}

static void
on_discoverable_changed (GObject *obj, GParamSpec *pspec, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    gboolean active = adw_switch_row_get_active (ADW_SWITCH_ROW (obj));
    (void) pspec;
    if (!self->bt)
        return;
    bluetooth_manager_set_discoverable (self->bt, active, self->cfg.discoverable_timeout);
}

static void
on_auto_reconnect_changed (GObject *obj, GParamSpec *pspec, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    (void) pspec;
    self->cfg.auto_reconnect = adw_switch_row_get_active (ADW_SWITCH_ROW (obj));
    app_config_save (&self->cfg);
    if (self->bt)
        bluetooth_manager_configure (self->bt,
                                     self->cfg.display_name,
                                     self->cfg.auto_reconnect,
                                     self->cfg.saved_device_address);
}

static void
on_name_changed (GObject *obj, GParamSpec *pspec, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    const char *text;
    (void) pspec;

    text = gtk_editable_get_text (GTK_EDITABLE (obj));
    if (!text || !*text)
        text = "Big Headphones";
    g_strlcpy (self->cfg.display_name, text, sizeof self->cfg.display_name);
    app_config_save (&self->cfg);
    if (self->bt)
        bluetooth_manager_configure (self->bt,
                                     self->cfg.display_name,
                                     self->cfg.auto_reconnect,
                                     self->cfg.saved_device_address);
}

static void
on_disconnect (GtkButton *button, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    (void) button;
    if (!self->bt)
        return;
    bluetooth_manager_disconnect (self->bt);
}

static void
on_help (GtkButton *button, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    AdwDialog *dialog;
    char *body;

    (void) button;
    body = g_strdup_printf (
        "1. Tap \"Pair iPhone\" in this app.\n"
        "2. On your iPhone: Settings → Bluetooth → tap \"%s\".\n"
        "3. Confirm the pairing code on BOTH devices within 30 seconds.\n"
        "4. Play music on your iPhone.\n"
        "5. Open Control Center → tap the audio icon → select \"%s\".\n\n"
        "If pairing times out, keep the app open and try again.",
        self->cfg.display_name, self->cfg.display_name);

    dialog = adw_alert_dialog_new ("Connect your iPhone", body);
    adw_alert_dialog_add_response (ADW_ALERT_DIALOG (dialog), "ok", "Got it");
    adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (dialog), "ok", ADW_RESPONSE_SUGGESTED);
    adw_dialog_present (dialog, GTK_WIDGET (self));
    g_free (body);
}

static gboolean
on_close_request (GtkWindow *window, gpointer user_data)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (user_data);
    (void) window;
    audio_monitor_stop (self->audio);
    if (self->bt)
        bluetooth_manager_stop (self->bt);
    return FALSE;
}

static void
apply_css (PhoneAudioWindow *self)
{
    GtkCssProvider *provider;
    const char *css =
        ".main-content { background: alpha(@window_bg_color, 0.98); }"
        ".device-chip {"
        "  background: alpha(@accent_bg_color, 0.15);"
        "  border-radius: 999px;"
        "  padding: 8px 16px;"
        "}"
        ".status-icon { transition: color 200ms ease; }"
        ".status-waiting { color: @accent_color; }"
        ".status-connected { color: #2ec27e; }"
        ".status-streaming { color: #9141ff; }";

    (void) self;
    provider = gtk_css_provider_new ();
    gtk_css_provider_load_from_string (provider, css);
    gtk_style_context_add_provider_for_display (
        gdk_display_get_default (),
        GTK_STYLE_PROVIDER (provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref (provider);
}

static void
phone_audio_window_dispose (GObject *object)
{
    PhoneAudioWindow *self = PHONE_AUDIO_WINDOW (object);

    g_clear_pointer (&self->bt, bluetooth_manager_free);
    g_clear_pointer (&self->audio, audio_monitor_free);

    G_OBJECT_CLASS (phone_audio_window_parent_class)->dispose (object);
}

static void
phone_audio_window_class_init (PhoneAudioWindowClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    object_class->dispose = phone_audio_window_dispose;
}

static void
phone_audio_window_init (PhoneAudioWindow *self)
{
    GtkWidget *toolbar;
    GtkWidget *header;
    GtkWidget *content;
    GtkWidget *hero;
    GtkWidget *scrolled;
    GtkWidget *clamp;
    GtkWidget *controls;
    GtkWidget *actions;
    GtkWidget *vol_box;
    GtkWidget *low_icon;
    GtkWidget *high_icon;
    GtkWidget *phone_icon;

    gtk_window_set_title (GTK_WINDOW (self), "Big Headphones");
    gtk_window_set_default_size (GTK_WINDOW (self), 480, 720);

    app_config_load (&self->cfg);

    self->audio = audio_monitor_new (on_stream_changed, self);
    self->bt = bluetooth_manager_new (on_bt_state, on_bt_error, self);
    if (!self->bt) {
        AdwDialog *dialog = adw_alert_dialog_new (
            "Bluetooth unavailable",
            "No Bluetooth adapter was found. Check that Bluetooth is enabled "
            "and the bluetooth service is running.");
        adw_alert_dialog_add_response (ADW_ALERT_DIALOG (dialog), "ok", "OK");
        adw_dialog_present (dialog, GTK_WIDGET (self));
    } else {
        bluetooth_manager_configure (self->bt,
                                     self->cfg.display_name,
                                     self->cfg.auto_reconnect,
                                     self->cfg.saved_device_address);
        bluetooth_manager_set_pairing_callback (self->bt, on_pairing_request, self);
    }

    toolbar = adw_toolbar_view_new ();
    header = adw_header_bar_new ();
    adw_header_bar_set_title_widget (ADW_HEADER_BAR (header),
                                     gtk_label_new ("Big Headphones"));
    adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (toolbar), header);

    content = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class (content, "main-content");

    hero = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_halign (hero, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top (hero, 28);
    gtk_widget_set_margin_bottom (hero, 12);
    gtk_widget_set_margin_start (hero, 24);
    gtk_widget_set_margin_end (hero, 24);

    self->status_icon = gtk_image_new_from_icon_name ("audio-headphones-symbolic");
    gtk_image_set_pixel_size (GTK_IMAGE (self->status_icon), 96);
    gtk_widget_add_css_class (self->status_icon, "status-icon");

    self->spinner = adw_spinner_new ();
    gtk_widget_set_size_request (self->spinner, 96, 96);
    gtk_widget_set_visible (self->spinner, FALSE);

    self->status_badge = gtk_label_new ("");
    gtk_widget_add_css_class (self->status_badge, "caption");
    gtk_widget_add_css_class (self->status_badge, "dim-label");

    self->status_title = gtk_label_new ("Ready to pair");
    gtk_widget_add_css_class (self->status_title, "title-1");

    self->status_subtitle = gtk_label_new ("Your PC will appear as a Bluetooth speaker");
    gtk_widget_add_css_class (self->status_subtitle, "dim-label");
    gtk_label_set_wrap (GTK_LABEL (self->status_subtitle), TRUE);
    gtk_label_set_justify (GTK_LABEL (self->status_subtitle), GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars (GTK_LABEL (self->status_subtitle), 36);

    self->device_chip = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class (self->device_chip, "device-chip");
    gtk_widget_set_halign (self->device_chip, GTK_ALIGN_CENTER);
    gtk_widget_set_visible (self->device_chip, FALSE);
    phone_icon = gtk_image_new_from_icon_name ("phone-symbolic");
    gtk_image_set_pixel_size (GTK_IMAGE (phone_icon), 16);
    self->device_label = gtk_label_new ("");
    gtk_widget_add_css_class (self->device_label, "heading");
    gtk_box_append (GTK_BOX (self->device_chip), phone_icon);
    gtk_box_append (GTK_BOX (self->device_chip), self->device_label);

    gtk_box_append (GTK_BOX (hero), self->status_icon);
    gtk_box_append (GTK_BOX (hero), self->spinner);
    gtk_box_append (GTK_BOX (hero), self->status_badge);
    gtk_box_append (GTK_BOX (hero), self->status_title);
    gtk_box_append (GTK_BOX (hero), self->status_subtitle);
    gtk_box_append (GTK_BOX (hero), self->device_chip);
    gtk_box_append (GTK_BOX (content), hero);

    self->volume_group = adw_preferences_group_new ();
    adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (self->volume_group), "PC Speaker Volume");
    gtk_widget_set_margin_top (self->volume_group, 8);
    gtk_widget_set_margin_start (self->volume_group, 12);
    gtk_widget_set_margin_end (self->volume_group, 12);

    vol_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_start (vol_box, 18);
    gtk_widget_set_margin_end (vol_box, 18);
    gtk_widget_set_margin_top (vol_box, 4);
    gtk_widget_set_margin_bottom (vol_box, 14);
    low_icon = gtk_image_new_from_icon_name ("audio-volume-muted-symbolic");
    high_icon = gtk_image_new_from_icon_name ("audio-volume-high-symbolic");
    self->volume_scale = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0.0, 1.0, 0.01);
    gtk_widget_set_hexpand (self->volume_scale, TRUE);
    self->updating_volume = TRUE;
    gtk_range_set_value (GTK_RANGE (self->volume_scale), audio_monitor_get_volume (self->audio));
    self->updating_volume = FALSE;
    g_signal_connect (self->volume_scale, "value-changed", G_CALLBACK (on_volume_changed), self);
    gtk_box_append (GTK_BOX (vol_box), low_icon);
    gtk_box_append (GTK_BOX (vol_box), self->volume_scale);
    gtk_box_append (GTK_BOX (vol_box), high_icon);
    adw_preferences_group_add (ADW_PREFERENCES_GROUP (self->volume_group), vol_box);
    gtk_box_append (GTK_BOX (content), self->volume_group);

    controls = adw_preferences_group_new ();
    adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (controls), "Connection");
    gtk_widget_set_margin_top (controls, 8);
    gtk_widget_set_margin_start (controls, 12);
    gtk_widget_set_margin_end (controls, 12);

    self->discoverable_row = adw_switch_row_new ();
    adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->discoverable_row), "Discoverable");
    adw_action_row_set_subtitle (ADW_ACTION_ROW (self->discoverable_row),
                                 "Show this PC in iPhone Bluetooth settings");
    adw_switch_row_set_active (ADW_SWITCH_ROW (self->discoverable_row), TRUE);
    g_signal_connect (self->discoverable_row, "notify::active",
                      G_CALLBACK (on_discoverable_changed), self);
    adw_preferences_group_add (ADW_PREFERENCES_GROUP (controls), self->discoverable_row);

    self->auto_reconnect_row = adw_switch_row_new ();
    adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->auto_reconnect_row), "Auto-reconnect");
    adw_action_row_set_subtitle (ADW_ACTION_ROW (self->auto_reconnect_row),
                                 "Reconnect to your iPhone when it is nearby");
    adw_switch_row_set_active (ADW_SWITCH_ROW (self->auto_reconnect_row), self->cfg.auto_reconnect);
    g_signal_connect (self->auto_reconnect_row, "notify::active",
                      G_CALLBACK (on_auto_reconnect_changed), self);
    adw_preferences_group_add (ADW_PREFERENCES_GROUP (controls), self->auto_reconnect_row);

    self->name_row = adw_entry_row_new ();
    adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->name_row), "Bluetooth name");
    gtk_editable_set_text (GTK_EDITABLE (self->name_row), self->cfg.display_name);
    g_signal_connect (self->name_row, "notify::text", G_CALLBACK (on_name_changed), self);
    adw_preferences_group_add (ADW_PREFERENCES_GROUP (controls), self->name_row);
    gtk_box_append (GTK_BOX (content), controls);

    actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_halign (actions, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top (actions, 8);
    gtk_widget_set_margin_bottom (actions, 24);
    gtk_widget_set_margin_start (actions, 24);
    gtk_widget_set_margin_end (actions, 24);

    self->disconnect_btn = gtk_button_new_with_label ("Disconnect");
    gtk_widget_add_css_class (self->disconnect_btn, "destructive-action");
    gtk_widget_set_sensitive (self->disconnect_btn, FALSE);
    g_signal_connect (self->disconnect_btn, "clicked", G_CALLBACK (on_disconnect), self);

    self->pair_btn = gtk_button_new_with_label ("Pair iPhone");
    gtk_widget_add_css_class (self->pair_btn, "suggested-action");
    g_signal_connect (self->pair_btn, "clicked", G_CALLBACK (on_pair_clicked), self);

    {
        GtkWidget *help_btn = gtk_button_new_with_label ("How to connect");
        g_signal_connect (help_btn, "clicked", G_CALLBACK (on_help), self);
        gtk_box_append (GTK_BOX (actions), self->pair_btn);
        gtk_box_append (GTK_BOX (actions), self->disconnect_btn);
        gtk_box_append (GTK_BOX (actions), help_btn);
    }
    gtk_box_append (GTK_BOX (content), actions);

    clamp = adw_clamp_new ();
    adw_clamp_set_maximum_size (ADW_CLAMP (clamp), 520);
    adw_clamp_set_tightening_threshold (ADW_CLAMP (clamp), 600);
    adw_clamp_set_child (ADW_CLAMP (clamp), content);

    scrolled = gtk_scrolled_window_new ();
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled),
                                    GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), clamp);
    adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (toolbar), scrolled);
    adw_application_window_set_content (ADW_APPLICATION_WINDOW (self), toolbar);

    apply_css (self);
    refresh_sink_description (self);
    if (self->bt) {
        bluetooth_manager_start (self->bt);
    }
    audio_monitor_start (self->audio);

    g_signal_connect (self, "close-request", G_CALLBACK (on_close_request), self);
}

AdwApplicationWindow *
phone_audio_window_new (AdwApplication *app)
{
    return g_object_new (phone_audio_window_get_type (), "application", app, NULL);
}
