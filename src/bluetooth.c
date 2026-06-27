#include "bluetooth.h"

#include <string.h>

#define BLUEZ_BUS       "org.bluez"
#define ADAPTER_IFACE   "org.bluez.Adapter1"
#define DEVICE_IFACE    "org.bluez.Device1"
#define AGENT_IFACE     "org.bluez.Agent1"
#define AGENT_MGR_IFACE "org.bluez.AgentManager1"
#define PROPS_IFACE     "org.freedesktop.DBus.Properties"
#define OBJ_MGR_IFACE   "org.freedesktop.DBus.ObjectManager"
#define AGENT_PATH      "/com/phoneaudio/agent"

static const char agent_introspection_xml[] =
    "<node>"
    "  <interface name='org.bluez.Agent1'>"
    "    <method name='Release'/>"
    "    <method name='RequestPinCode'>"
    "      <arg type='o' name='device' direction='in'/>"
    "      <arg type='s' name='pincode' direction='out'/>"
    "    </method>"
    "    <method name='DisplayPinCode'>"
    "      <arg type='o' name='device' direction='in'/>"
    "      <arg type='s' name='pincode' direction='in'/>"
    "    </method>"
    "    <method name='RequestPasskey'>"
    "      <arg type='o' name='device' direction='in'/>"
    "      <arg type='u' name='passkey' direction='out'/>"
    "    </method>"
    "    <method name='DisplayPasskey'>"
    "      <arg type='o' name='device' direction='in'/>"
    "      <arg type='u' name='passkey' direction='in'/>"
    "      <arg type='q' name='entered' direction='in'/>"
    "    </method>"
    "    <method name='RequestConfirmation'>"
    "      <arg type='o' name='device' direction='in'/>"
    "      <arg type='u' name='passkey' direction='in'/>"
    "    </method>"
    "    <method name='RequestAuthorization'>"
    "      <arg type='o' name='device' direction='in'/>"
    "    </method>"
    "    <method name='AuthorizeService'>"
    "      <arg type='o' name='device' direction='in'/>"
    "      <arg type='s' name='uuid' direction='in'/>"
    "    </method>"
    "    <method name='Cancel'/>"
    "  </interface>"
    "</node>";

struct _BluetoothManager {
    GDBusConnection *conn;
    BtStateCallback  state_cb;
    BtErrorCallback  error_cb;
    BtPairingCallback pairing_cb;
    gpointer         user_data;
    gpointer         pairing_user_data;

    char             adapter_path[256];
    char             display_name[128];
    char             saved_address[32];
    char             pending_phone_path[256];

    ConnState        state;
    BtDevice         active_device;
    gboolean         has_active_device;
    gboolean         auto_reconnect;

    guint            agent_reg_id;
    guint            added_sub;
    guint            removed_sub;
    guint            props_sub;
    guint            reconnect_id;
    guint            discovery_id;
};

static void set_state (BluetoothManager *mgr, ConnState state);
static void clear_reconnect (BluetoothManager *mgr);

static void
agent_method_call (GDBusConnection *connection,
                   const char *sender,
                   const char *object_path,
                   const char *interface_name,
                   const char *method_name,
                   GVariant *parameters,
                   GDBusMethodInvocation *invocation,
                   gpointer user_data)
{
    BluetoothManager *mgr = user_data;

    (void) connection;
    (void) sender;
    (void) object_path;
    (void) interface_name;

    if (g_strcmp0 (method_name, "RequestPinCode") == 0) {
        g_dbus_method_invocation_return_value (invocation, g_variant_new ("(s)", "0000"));
        return;
    }
    if (g_strcmp0 (method_name, "RequestPasskey") == 0) {
        g_dbus_method_invocation_return_value (invocation, g_variant_new ("(u)", 0));
        return;
    }
    if (g_strcmp0 (method_name, "RequestConfirmation") == 0 ||
        g_strcmp0 (method_name, "DisplayPasskey") == 0) {
        const char *device = NULL;
        guint32 passkey = 0;
        guint16 entered = 0;

        if (g_strcmp0 (method_name, "RequestConfirmation") == 0)
            g_variant_get (parameters, "(&ou)", &device, &passkey);
        else
            g_variant_get (parameters, "(&ouq)", &device, &passkey, &entered);

        if (mgr && mgr->pairing_cb) {
            char *name = NULL;
            if (device) {
                GVariant *result;
                GError *error = NULL;

                result = g_dbus_connection_call_sync (mgr->conn,
                                                      BLUEZ_BUS,
                                                      device,
                                                      PROPS_IFACE,
                                                      "Get",
                                                      g_variant_new ("(ss)", DEVICE_IFACE, "Alias"),
                                                      G_VARIANT_TYPE ("(v)"),
                                                      G_DBUS_CALL_FLAGS_NONE,
                                                      -1,
                                                      NULL,
                                                      &error);
                if (result) {
                    GVariant *v;
                    g_variant_get (result, "(v)", &v);
                    name = g_variant_dup_string (v, NULL);
                    g_variant_unref (v);
                    g_variant_unref (result);
                }
                g_clear_error (&error);
            }
            mgr->pairing_cb (name ? name : "iPhone", passkey, mgr->pairing_user_data);
            g_free (name);
        }
    }

    g_dbus_method_invocation_return_value (invocation, NULL);
}

static const GDBusInterfaceVTable agent_vtable = {
    .method_call = agent_method_call,
};

static GDBusNodeInfo *agent_node_info = NULL;

static gboolean
register_agent (BluetoothManager *mgr)
{
    GError *error = NULL;

    if (!agent_node_info) {
        agent_node_info = g_dbus_node_info_new_for_xml (agent_introspection_xml, &error);
        if (!agent_node_info) {
            g_warning ("Agent introspection failed: %s", error ? error->message : "unknown");
            g_clear_error (&error);
            return FALSE;
        }
    }

    mgr->agent_reg_id = g_dbus_connection_register_object (mgr->conn,
                                                           AGENT_PATH,
                                                           agent_node_info->interfaces[0],
                                                           &agent_vtable,
                                                           mgr,
                                                           NULL,
                                                           &error);
    if (error) {
        g_warning ("Agent register failed: %s", error->message);
        g_clear_error (&error);
        return FALSE;
    }

    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 "/org/bluez",
                                 AGENT_MGR_IFACE,
                                 "RegisterAgent",
                                 g_variant_new ("(os)", AGENT_PATH, "DisplayYesNo"),
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    if (error) {
        g_warning ("RegisterAgent failed: %s", error->message);
        g_clear_error (&error);
        return FALSE;
    }

    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 "/org/bluez",
                                 AGENT_MGR_IFACE,
                                 "RequestDefaultAgent",
                                 g_variant_new ("(o)", AGENT_PATH),
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    g_clear_error (&error);
    return TRUE;
}

static void
request_default_agent (BluetoothManager *mgr)
{
    GError *error = NULL;

    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 "/org/bluez",
                                 AGENT_MGR_IFACE,
                                 "RequestDefaultAgent",
                                 g_variant_new ("(o)", AGENT_PATH),
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    if (error) {
        g_warning ("RequestDefaultAgent failed: %s", error->message);
        g_clear_error (&error);
    }
}

static void
start_discovery (BluetoothManager *mgr)
{
    GError *error = NULL;

    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 mgr->adapter_path,
                                 ADAPTER_IFACE,
                                 "StartDiscovery",
                                 NULL,
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    g_clear_error (&error);
}

static gboolean
is_apple_device (GVariant *props)
{
    GVariant *md;
    GVariantIter iter;
    guint16 key;

    md = g_variant_lookup_value (props, "ManufacturerData", G_VARIANT_TYPE ("a{qv}"));
    if (!md)
        return FALSE;

    g_variant_iter_init (&iter, md);
    while (g_variant_iter_loop (&iter, "{qv}", &key, NULL)) {
        if (key == 0x004C || key == 0x4C00) {
            g_variant_unref (md);
            return TRUE;
        }
    }
    g_variant_unref (md);
    return FALSE;
}

static gboolean
find_adapter (BluetoothManager *mgr)
{
    GVariant *result;
    GError *error = NULL;
    GVariantIter *objects;
    const char *path;
    GVariant *ifaces;

    result = g_dbus_connection_call_sync (mgr->conn,
                                          BLUEZ_BUS,
                                          "/",
                                          OBJ_MGR_IFACE,
                                          "GetManagedObjects",
                                          NULL,
                                          G_VARIANT_TYPE ("(a{oa{sa{sv}}})"),
                                          G_DBUS_CALL_FLAGS_NONE,
                                          -1,
                                          NULL,
                                          &error);
    if (!result)
        return FALSE;

    g_variant_get (result, "(a{oa{sa{sv}}})", &objects);
    while (g_variant_iter_loop (objects, "{&o@a{sa{sv}}}", &path, &ifaces)) {
        if (g_variant_lookup (ifaces, ADAPTER_IFACE, "@a{sv}", NULL)) {
            g_strlcpy (mgr->adapter_path, path, sizeof mgr->adapter_path);
            break;
        }
    }
    g_variant_iter_free (objects);
    g_variant_unref (result);

    return mgr->adapter_path[0] != '\0';
}

static gboolean
set_adapter_prop (BluetoothManager *mgr, const char *key, GVariant *value)
{
    GError *error = NULL;

    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 mgr->adapter_path,
                                 PROPS_IFACE,
                                 "Set",
                                 g_variant_new ("(ssv)", ADAPTER_IFACE, key, value),
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    if (error) {
        g_warning ("Adapter Set %s failed: %s", key, error->message);
        g_clear_error (&error);
        return FALSE;
    }
    return TRUE;
}

static void
set_alias (BluetoothManager *mgr)
{
    set_adapter_prop (mgr, "Alias", g_variant_new_string (mgr->display_name));
}

static void
set_discoverable_internal (BluetoothManager *mgr, gboolean enabled, guint timeout_sec)
{
    set_adapter_prop (mgr, "Discoverable", g_variant_new_boolean (enabled));
    set_adapter_prop (mgr, "Pairable", g_variant_new_boolean (enabled));
    if (enabled)
        set_adapter_prop (mgr, "DiscoverableTimeout", g_variant_new_uint32 (timeout_sec));
}

static char *
variant_to_string (GVariant *dict, const char *key)
{
    GVariant *v = g_variant_lookup_value (dict, key, G_VARIANT_TYPE_STRING);
    char *out;

    if (!v)
        return NULL;
    out = g_variant_dup_string (v, NULL);
    g_variant_unref (v);
    return out;
}

static gboolean
variant_to_bool (GVariant *dict, const char *key)
{
    GVariant *v = g_variant_lookup_value (dict, key, G_VARIANT_TYPE_BOOLEAN);
    gboolean out = FALSE;

    if (v) {
        out = g_variant_get_boolean (v);
        g_variant_unref (v);
    }
    return out;
}

static guint32
variant_to_uint32 (GVariant *dict, const char *key)
{
    GVariant *v = g_variant_lookup_value (dict, key, G_VARIANT_TYPE_UINT32);
    guint32 out = 0;

    if (v) {
        out = g_variant_get_uint32 (v);
        g_variant_unref (v);
    }
    return out;
}

static gboolean
name_contains_phone (const char *name)
{
    char lower[256];
    const char *tokens[] = {"iphone", "ipad", "ipod", NULL};

    if (!name || !*name)
        return FALSE;

    g_strlcpy (lower, name, sizeof lower);
    for (int i = 0; lower[i]; i++)
        lower[i] = (char) g_ascii_tolower (lower[i]);

    for (int i = 0; tokens[i]; i++) {
        if (strstr (lower, tokens[i]))
            return TRUE;
    }
    return FALSE;
}

static gboolean
looks_like_phone (BluetoothManager *mgr, GVariant *props)
{
    char *name;
    char *alias;
    char *address;
    char *icon;
    guint32 dev_class;
    guint major;
    gboolean is_phone;

    name = variant_to_string (props, "Name");
    alias = variant_to_string (props, "Alias");
    address = variant_to_string (props, "Address");
    icon = variant_to_string (props, "Icon");
    dev_class = variant_to_uint32 (props, "Class");
    major = (dev_class >> 8) & 0x1F;
    is_phone = (icon && g_strcmp0 (icon, "phone") == 0) || major == 2;

    if (mgr->saved_address[0] && address &&
        g_ascii_strcasecmp (mgr->saved_address, address) == 0) {
        g_free (name);
        g_free (alias);
        g_free (address);
        g_free (icon);
        return TRUE;
    }

    if (name_contains_phone (name) || name_contains_phone (alias) ||
        is_apple_device (props) || is_phone) {
        g_free (name);
        g_free (alias);
        g_free (address);
        g_free (icon);
        return TRUE;
    }

    g_free (name);
    g_free (alias);
    g_free (address);
    g_free (icon);
    return FALSE;
}

static void
fill_device (BtDevice *dev, const char *path, GVariant *props)
{
    char *name;
    char *alias;
    char *address;

    g_strlcpy (dev->path, path, sizeof dev->path);
    address = variant_to_string (props, "Address");
    name = variant_to_string (props, "Name");
    alias = variant_to_string (props, "Alias");

    if (address)
        g_strlcpy (dev->address, address, sizeof dev->address);
    if (name && *name)
        g_strlcpy (dev->name, name, sizeof dev->name);
    else if (alias && *alias)
        g_strlcpy (dev->name, alias, sizeof dev->name);
    else
        g_strlcpy (dev->name, "Unknown device", sizeof dev->name);

    dev->connected = variant_to_bool (props, "Connected");
    dev->paired = variant_to_bool (props, "Paired");
    dev->trusted = variant_to_bool (props, "Trusted");

    g_free (address);
    g_free (name);
    g_free (alias);
}

static void
trust_device (BluetoothManager *mgr, const char *path)
{
    GError *error = NULL;

    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 path,
                                 PROPS_IFACE,
                                 "Set",
                                 g_variant_new ("(ssv)", DEVICE_IFACE, "Trusted", g_variant_new_boolean (TRUE)),
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    g_clear_error (&error);
}

static char *
device_path_for_address (BluetoothManager *mgr, const char *address)
{
    GVariant *result;
    GError *error = NULL;
    GVariantIter *objects;
    const char *path;
    GVariant *ifaces;
    char *found = NULL;

    result = g_dbus_connection_call_sync (mgr->conn,
                                          BLUEZ_BUS,
                                          "/",
                                          OBJ_MGR_IFACE,
                                          "GetManagedObjects",
                                          NULL,
                                          G_VARIANT_TYPE ("(a{oa{sa{sv}}})"),
                                          G_DBUS_CALL_FLAGS_NONE,
                                          -1,
                                          NULL,
                                          &error);
    if (!result)
        return NULL;

    g_variant_get (result, "(a{oa{sa{sv}}})", &objects);
    while (g_variant_iter_loop (objects, "{&o@a{sa{sv}}}", &path, &ifaces)) {
        GVariant *props;

        if (g_variant_lookup (ifaces, DEVICE_IFACE, "@a{sv}", &props)) {
            char *addr = variant_to_string (props, "Address");
            if (addr && g_ascii_strcasecmp (addr, address) == 0)
                found = g_strdup (path);
            g_free (addr);
            g_variant_unref (props);
        }
        if (found)
            break;
    }
    g_variant_iter_free (objects);
    g_variant_unref (result);
    return found;
}

static gboolean
connect_address (gpointer user_data)
{
    BluetoothManager *mgr = user_data;
    char *path;
    GError *error = NULL;

    mgr->reconnect_id = 0;

    if (mgr->has_active_device && mgr->active_device.connected)
        return G_SOURCE_REMOVE;

    path = device_path_for_address (mgr, mgr->saved_address[0] ? mgr->saved_address : "");
    if (!path)
        return G_SOURCE_REMOVE;

    set_state (mgr, CONN_STATE_CONNECTING);
    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 path,
                                 DEVICE_IFACE,
                                 "Connect",
                                 NULL,
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    if (error) {
        g_message ("Connect failed: %s", error->message);
        if (mgr->state == CONN_STATE_CONNECTING)
            set_state (mgr, CONN_STATE_WAITING);
        g_clear_error (&error);
    }

    g_free (path);
    return G_SOURCE_REMOVE;
}

static void
schedule_reconnect (BluetoothManager *mgr, const char *address, guint delay_ms)
{
    if (!mgr->auto_reconnect || !address || !*address)
        return;

    g_strlcpy (mgr->saved_address, address, sizeof mgr->saved_address);
    clear_reconnect (mgr);
    mgr->reconnect_id = g_timeout_add (delay_ms, connect_address, mgr);
}

static void
clear_reconnect (BluetoothManager *mgr)
{
    if (mgr->reconnect_id) {
        g_source_remove (mgr->reconnect_id);
        mgr->reconnect_id = 0;
    }
}

static void
set_state (BluetoothManager *mgr, ConnState state)
{
    if (mgr->state == state)
        return;
    mgr->state = state;
    if (mgr->state_cb)
        mgr->state_cb (state, mgr->has_active_device ? &mgr->active_device : NULL, mgr->user_data);
}

static void
handle_device (BluetoothManager *mgr, const char *path, GVariant *props, const char *changed_key)
{
    BtDevice info;

    if (!looks_like_phone (mgr, props))
        return;

    fill_device (&info, path, props);

    if (info.paired && !info.trusted)
        trust_device (mgr, path);

    if (!info.paired && (info.connected || mgr->state == CONN_STATE_WAITING)) {
        g_strlcpy (mgr->pending_phone_path, path, sizeof mgr->pending_phone_path);
        if (info.address[0])
            g_strlcpy (mgr->saved_address, info.address, sizeof mgr->saved_address);
        if (mgr->pairing_cb && changed_key &&
            (g_strcmp0 (changed_key, "Paired") == 0 ||
             g_strcmp0 (changed_key, "Connected") == 0 ||
             g_strcmp0 (changed_key, "Name") == 0))
            mgr->pairing_cb (info.name, 0, mgr->pairing_user_data);
    }

    if (info.connected && info.paired) {
        mgr->active_device = info;
        mgr->has_active_device = TRUE;
        if (!mgr->saved_address[0] || g_ascii_strcasecmp (mgr->saved_address, info.address) == 0)
            g_strlcpy (mgr->saved_address, info.address, sizeof mgr->saved_address);
        set_state (mgr, CONN_STATE_CONNECTED);
        clear_reconnect (mgr);
        return;
    }

    if (changed_key && g_strcmp0 (changed_key, "Connected") == 0 && !info.connected) {
        if (mgr->has_active_device && g_strcmp0 (mgr->active_device.path, path) == 0) {
            char addr[32];
            g_strlcpy (addr, mgr->active_device.address, sizeof addr);
            mgr->has_active_device = FALSE;
            set_state (mgr, CONN_STATE_WAITING);
            schedule_reconnect (mgr, addr, 5000);
        }
        return;
    }

    if (info.paired && mgr->auto_reconnect && !info.connected) {
        if (!mgr->saved_address[0] || g_ascii_strcasecmp (mgr->saved_address, info.address) == 0)
            schedule_reconnect (mgr, info.address, 2000);
    }
}

static void
scan_devices (BluetoothManager *mgr)
{
    GVariant *result;
    GError *error = NULL;
    GVariantIter *objects;
    const char *path;
    GVariant *ifaces;

    result = g_dbus_connection_call_sync (mgr->conn,
                                          BLUEZ_BUS,
                                          "/",
                                          OBJ_MGR_IFACE,
                                          "GetManagedObjects",
                                          NULL,
                                          G_VARIANT_TYPE ("(a{oa{sa{sv}}})"),
                                          G_DBUS_CALL_FLAGS_NONE,
                                          -1,
                                          NULL,
                                          &error);
    if (!result)
        return;

    g_variant_get (result, "(a{oa{sa{sv}}})", &objects);
    while (g_variant_iter_loop (objects, "{&o@a{sa{sv}}}", &path, &ifaces)) {
        GVariant *props;
        if (g_variant_lookup (ifaces, DEVICE_IFACE, "@a{sv}", &props)) {
            handle_device (mgr, path, props, NULL);
            g_variant_unref (props);
        }
    }
    g_variant_iter_free (objects);
    g_variant_unref (result);
}

static void
on_interfaces_added (GDBusConnection *conn,
                     const char *sender,
                     const char *object_path,
                     const char *interface,
                     const char *signal,
                     GVariant *params,
                     gpointer user_data)
{
    BluetoothManager *mgr = user_data;
    const char *path;
    GVariantIter *ifaces_iter;
    const char *iface_name;
    GVariant *props;

    (void) conn;
    (void) sender;
    (void) interface;
    (void) signal;

    g_variant_get (params, "(&o@a{sa{sv}})", &path, &ifaces_iter);
    while (g_variant_iter_loop (ifaces_iter, "{&sa{sv}}", &iface_name, &props)) {
        if (g_strcmp0 (iface_name, DEVICE_IFACE) == 0)
            handle_device (mgr, path, props, NULL);
    }
}

static void
on_interfaces_removed (GDBusConnection *conn,
                       const char *sender,
                       const char *object_path,
                       const char *interface,
                       const char *signal,
                       GVariant *params,
                       gpointer user_data)
{
    BluetoothManager *mgr = user_data;
    const char *path;
    GVariantIter *ifaces;

    (void) conn;
    (void) sender;
    (void) interface;
    (void) signal;

    g_variant_get (params, "(&oas)", &path, &ifaces);
    if (mgr->has_active_device && g_strcmp0 (mgr->active_device.path, path) == 0) {
        char addr[32];
        const char *iface;

        g_strlcpy (addr, mgr->active_device.address, sizeof addr);
        while (g_variant_iter_loop (ifaces, "&s", &iface)) {
            if (g_strcmp0 (iface, DEVICE_IFACE) == 0) {
                mgr->has_active_device = FALSE;
                set_state (mgr, CONN_STATE_WAITING);
                schedule_reconnect (mgr, addr, 5000);
                break;
            }
        }
    }
}

static void
on_properties_changed (GDBusConnection *conn,
                       const char *sender,
                       const char *object_path,
                       const char *interface,
                       const char *signal,
                       GVariant *params,
                       gpointer user_data)
{
    BluetoothManager *mgr = user_data;
    const char *iface;
    GVariant *changed;
    GVariant *props;
    const char *changed_key = NULL;
    GError *error = NULL;
    GVariant *result;

    (void) conn;
    (void) sender;
    (void) interface;
    (void) signal;

    g_variant_get (params, "(&s@a{sv}@as)", &iface, &changed, NULL);
    if (g_strcmp0 (iface, DEVICE_IFACE) != 0) {
        g_variant_unref (changed);
        return;
    }

    {
        GVariantIter iter;
        g_variant_iter_init (&iter, changed);
        g_variant_iter_loop (&iter, "{&sv}", &changed_key, NULL);
    }
    g_variant_unref (changed);

    result = g_dbus_connection_call_sync (mgr->conn,
                                          BLUEZ_BUS,
                                          object_path,
                                          PROPS_IFACE,
                                          "GetAll",
                                          g_variant_new ("(s)", DEVICE_IFACE),
                                          G_VARIANT_TYPE ("(a{sv})"),
                                          G_DBUS_CALL_FLAGS_NONE,
                                          -1,
                                          NULL,
                                          &error);
    if (!result) {
        g_clear_error (&error);
        return;
    }

    g_variant_get (result, "(@a{sv})", &props);
    handle_device (mgr, object_path, props, changed_key);
    g_variant_unref (props);
    g_variant_unref (result);
}

BluetoothManager *
bluetooth_manager_new (BtStateCallback state_cb, BtErrorCallback error_cb, gpointer user_data)
{
    BluetoothManager *mgr = g_new0 (BluetoothManager, 1);
    GError *error = NULL;

    mgr->state_cb = state_cb;
    mgr->error_cb = error_cb;
    mgr->user_data = user_data;
    mgr->state = CONN_STATE_OFF;
    mgr->auto_reconnect = TRUE;
    g_strlcpy (mgr->display_name, "Big Headphones", sizeof mgr->display_name);

    mgr->conn = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, &error);
    if (!mgr->conn) {
        if (error_cb)
            error_cb (error->message, user_data);
        g_clear_error (&error);
        g_free (mgr);
        return NULL;
    }

    if (!find_adapter (mgr)) {
        if (error_cb)
            error_cb ("No Bluetooth adapter found.", user_data);
        g_object_unref (mgr->conn);
        g_free (mgr);
        return NULL;
    }

    register_agent (mgr);

    mgr->added_sub = g_dbus_connection_signal_subscribe (mgr->conn,
                                                         BLUEZ_BUS,
                                                         OBJ_MGR_IFACE,
                                                         "InterfacesAdded",
                                                         "/",
                                                         NULL,
                                                         G_DBUS_SIGNAL_FLAGS_NONE,
                                                         on_interfaces_added,
                                                         mgr,
                                                         NULL);
    mgr->removed_sub = g_dbus_connection_signal_subscribe (mgr->conn,
                                                           BLUEZ_BUS,
                                                           OBJ_MGR_IFACE,
                                                           "InterfacesRemoved",
                                                           "/",
                                                           NULL,
                                                           G_DBUS_SIGNAL_FLAGS_NONE,
                                                           on_interfaces_removed,
                                                           mgr,
                                                           NULL);
    mgr->props_sub = g_dbus_connection_signal_subscribe (mgr->conn,
                                                         BLUEZ_BUS,
                                                         PROPS_IFACE,
                                                         "PropertiesChanged",
                                                         NULL,
                                                         DEVICE_IFACE,
                                                         G_DBUS_SIGNAL_FLAGS_NONE,
                                                         on_properties_changed,
                                                         mgr,
                                                         NULL);

    scan_devices (mgr);
    return mgr;
}

void
bluetooth_manager_free (BluetoothManager *mgr)
{
    if (!mgr)
        return;

    clear_reconnect (mgr);

    if (mgr->conn) {
        if (mgr->added_sub)
            g_dbus_connection_signal_unsubscribe (mgr->conn, mgr->added_sub);
        if (mgr->removed_sub)
            g_dbus_connection_signal_unsubscribe (mgr->conn, mgr->removed_sub);
        if (mgr->props_sub)
            g_dbus_connection_signal_unsubscribe (mgr->conn, mgr->props_sub);
        if (mgr->agent_reg_id)
            g_dbus_connection_unregister_object (mgr->conn, mgr->agent_reg_id);
        g_object_unref (mgr->conn);
    }

    g_free (mgr);
}

void
bluetooth_manager_configure (BluetoothManager *mgr,
                             const char *display_name,
                             gboolean auto_reconnect,
                             const char *saved_address)
{
    g_return_if_fail (mgr != NULL);
    g_strlcpy (mgr->display_name, display_name && *display_name ? display_name : "Big Headphones",
               sizeof mgr->display_name);
    mgr->auto_reconnect = auto_reconnect;
    if (saved_address)
        g_strlcpy (mgr->saved_address, saved_address, sizeof mgr->saved_address);
    set_alias (mgr);
}

void
bluetooth_manager_start (BluetoothManager *mgr)
{
    g_return_if_fail (mgr != NULL);
    register_agent (mgr);
    request_default_agent (mgr);
    set_alias (mgr);
    set_discoverable_internal (mgr, TRUE, 300);
    start_discovery (mgr);
    set_state (mgr, CONN_STATE_WAITING);
    if (mgr->saved_address[0] && mgr->auto_reconnect)
        g_timeout_add (1500, connect_address, mgr);
}

void
bluetooth_manager_set_pairing_callback (BluetoothManager *mgr,
                                        BtPairingCallback cb,
                                        gpointer user_data)
{
    g_return_if_fail (mgr != NULL);
    mgr->pairing_cb = cb;
    mgr->pairing_user_data = user_data;
}

static gboolean
disconnect_path (BluetoothManager *mgr, const char *path)
{
    GError *error = NULL;

    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 path,
                                 DEVICE_IFACE,
                                 "Disconnect",
                                 NULL,
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    if (error) {
        g_clear_error (&error);
        return FALSE;
    }
    return TRUE;
}

gboolean
bluetooth_manager_pair_address (BluetoothManager *mgr, const char *address)
{
    char *path;
    GError *error = NULL;
    GVariant *props;
    gboolean connected = FALSE;
    gboolean paired = FALSE;

    g_return_val_if_fail (mgr != NULL, FALSE);
    g_return_val_if_fail (address && *address, FALSE);

    path = device_path_for_address (mgr, address);
    if (!path)
        return FALSE;

    props = g_dbus_connection_call_sync (mgr->conn,
                                         BLUEZ_BUS,
                                         path,
                                         PROPS_IFACE,
                                         "GetAll",
                                         g_variant_new ("(s)", DEVICE_IFACE),
                                         G_VARIANT_TYPE ("(a{sv})"),
                                         G_DBUS_CALL_FLAGS_NONE,
                                         -1,
                                         NULL,
                                         &error);
    if (props) {
        GVariant *values;
        g_variant_get (props, "(@a{sv})", &values);
        connected = variant_to_bool (values, "Connected");
        paired = variant_to_bool (values, "Paired");
        g_variant_unref (values);
        g_variant_unref (props);
    }
    g_clear_error (&error);

    if (connected && !paired)
        disconnect_path (mgr, path);

    request_default_agent (mgr);
    set_state (mgr, CONN_STATE_CONNECTING);

    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 path,
                                 DEVICE_IFACE,
                                 "Pair",
                                 NULL,
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 60000,
                                 NULL,
                                 &error);
    if (error) {
        if (mgr->error_cb)
            mgr->error_cb (error->message, mgr->user_data);
        g_clear_error (&error);
        set_state (mgr, CONN_STATE_WAITING);
        g_free (path);
        return FALSE;
    }

    trust_device (mgr, path);
    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 path,
                                 DEVICE_IFACE,
                                 "Connect",
                                 NULL,
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    g_clear_error (&error);
    g_free (path);
    return TRUE;
}

void
bluetooth_manager_stop (BluetoothManager *mgr)
{
    g_return_if_fail (mgr != NULL);
    clear_reconnect (mgr);
    set_discoverable_internal (mgr, FALSE, 0);
    set_state (mgr, CONN_STATE_OFF);
}

void
bluetooth_manager_set_discoverable (BluetoothManager *mgr, gboolean enabled, guint timeout_sec)
{
    g_return_if_fail (mgr != NULL);
    set_discoverable_internal (mgr, enabled, timeout_sec);
    if (enabled && mgr->state == CONN_STATE_OFF)
        set_state (mgr, CONN_STATE_WAITING);
}

void
bluetooth_manager_disconnect (BluetoothManager *mgr)
{
    GError *error = NULL;

    g_return_if_fail (mgr != NULL);
    if (!mgr->has_active_device)
        return;

    g_dbus_connection_call_sync (mgr->conn,
                                 BLUEZ_BUS,
                                 mgr->active_device.path,
                                 DEVICE_IFACE,
                                 "Disconnect",
                                 NULL,
                                 NULL,
                                 G_DBUS_CALL_FLAGS_NONE,
                                 -1,
                                 NULL,
                                 &error);
    if (error && mgr->error_cb)
        mgr->error_cb (error->message, mgr->user_data);
    g_clear_error (&error);
}

void
bluetooth_manager_set_streaming (BluetoothManager *mgr, gboolean streaming)
{
    g_return_if_fail (mgr != NULL);
    if (streaming && mgr->has_active_device && mgr->state == CONN_STATE_CONNECTED)
        set_state (mgr, CONN_STATE_STREAMING);
    else if (!streaming && mgr->state == CONN_STATE_STREAMING)
        set_state (mgr, CONN_STATE_CONNECTED);
}

ConnState
bluetooth_manager_get_state (BluetoothManager *mgr)
{
    return mgr ? mgr->state : CONN_STATE_OFF;
}

const BtDevice *
bluetooth_manager_get_device (BluetoothManager *mgr)
{
    return (mgr && mgr->has_active_device) ? &mgr->active_device : NULL;
}

char *
bluetooth_manager_get_saved_address (BluetoothManager *mgr)
{
    return mgr ? g_strdup (mgr->saved_address) : NULL;
}
