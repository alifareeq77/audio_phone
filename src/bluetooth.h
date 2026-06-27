#ifndef PHONE_AUDIO_BLUETOOTH_H
#define PHONE_AUDIO_BLUETOOTH_H

#include <gio/gio.h>
#include <glib.h>

typedef enum {
    CONN_STATE_OFF = 0,
    CONN_STATE_WAITING,
    CONN_STATE_CONNECTING,
    CONN_STATE_CONNECTED,
    CONN_STATE_STREAMING
} ConnState;

typedef struct {
    char     path[256];
    char     address[32];
    char     name[128];
    gboolean connected;
    gboolean paired;
    gboolean trusted;
} BtDevice;

typedef void (*BtStateCallback)  (ConnState state, const BtDevice *device, gpointer user_data);
typedef void (*BtErrorCallback)  (const char *message, gpointer user_data);
typedef void (*BtPairingCallback) (const char *device_name, guint32 passkey, gpointer user_data);

typedef struct _BluetoothManager BluetoothManager;

BluetoothManager *bluetooth_manager_new   (BtStateCallback state_cb,
                                           BtErrorCallback error_cb,
                                           gpointer user_data);
void              bluetooth_manager_set_pairing_callback (BluetoothManager *mgr,
                                                          BtPairingCallback cb,
                                                          gpointer user_data);
void              bluetooth_manager_free  (BluetoothManager *mgr);
void              bluetooth_manager_configure (BluetoothManager *mgr,
                                               const char *display_name,
                                               gboolean auto_reconnect,
                                               const char *saved_address);
void              bluetooth_manager_start  (BluetoothManager *mgr);
void              bluetooth_manager_stop   (BluetoothManager *mgr);
void              bluetooth_manager_set_discoverable (BluetoothManager *mgr,
                                                      gboolean enabled,
                                                      guint timeout_sec);
void              bluetooth_manager_disconnect (BluetoothManager *mgr);
gboolean          bluetooth_manager_pair_address (BluetoothManager *mgr, const char *address);
void              bluetooth_manager_set_streaming (BluetoothManager *mgr, gboolean streaming);
ConnState         bluetooth_manager_get_state (BluetoothManager *mgr);
const BtDevice   *bluetooth_manager_get_device (BluetoothManager *mgr);
char             *bluetooth_manager_get_saved_address (BluetoothManager *mgr);

#endif
