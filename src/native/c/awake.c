/* Keeps the computer from sleeping by itself: logind's idle inhibitor, held for as long as the file it gives stays open. */
#include <dbus/dbus.h>
#include <stdint.h>
#include <unistd.h>

/* The file that holds the computer awake for `kh_awake_end`; -1 when nothing answers. */
int32_t kh_awake(void) {
  DBusError error = DBUS_ERROR_INIT;
  int held = -1;
  DBusConnection *bus = dbus_bus_get_private(DBUS_BUS_SYSTEM, &error);
  if (bus) {
    dbus_connection_set_exit_on_disconnect(bus, false);
    DBusMessage *ask = dbus_message_new_method_call("org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "Inhibit");
    const char *what = "idle", *who = "Tsurugi", *why = "Tsurugi is running models or downloading them", *mode = "block";
    dbus_message_append_args(ask, DBUS_TYPE_STRING, &what, DBUS_TYPE_STRING, &who, DBUS_TYPE_STRING, &why, DBUS_TYPE_STRING, &mode, DBUS_TYPE_INVALID);
    DBusMessage *said = dbus_connection_send_with_reply_and_block(bus, ask, 1000, &error);
    dbus_message_unref(ask);
    if (said) {
      if (!dbus_message_get_args(said, &error, DBUS_TYPE_UNIX_FD, &held, DBUS_TYPE_INVALID)) held = -1;
      dbus_message_unref(said);
    }
    dbus_connection_close(bus);
    dbus_connection_unref(bus);
  }
  dbus_error_free(&error);
  return held;
}
void kh_awake_end(int32_t held) { if (held >= 0) close(held); }
