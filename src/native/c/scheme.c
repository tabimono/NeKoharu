/* Whether the desktop prefers dark, as its settings portal says, and when that changes. */
#include <dbus/dbus.h>
#include <stdint.h>
#include <string.h>

static const char *const PLACE = "org.freedesktop.portal.Settings", *const GROUP = "org.freedesktop.appearance", *const KEY = "color-scheme";
/* The number within the variants at `at`; -1 for something else. */
static int32_t number(DBusMessageIter at) {
  while (dbus_message_iter_get_arg_type(&at) == DBUS_TYPE_VARIANT) {
    DBusMessageIter in;
    dbus_message_iter_recurse(&at, &in);
    at = in;
  }
  uint32_t value;
  if (dbus_message_iter_get_arg_type(&at) != DBUS_TYPE_UINT32) return -1;
  return dbus_message_iter_get_basic(&at, &value), value == 1;
}
/* A bus that tells of changes; 0 without one. */
int64_t kh_scheme_open(void) {
  DBusError error = DBUS_ERROR_INIT;
  DBusConnection *bus = dbus_bus_get_private(DBUS_BUS_SESSION, &error);
  dbus_error_free(&error);
  if (!bus) return 0;
  dbus_connection_set_exit_on_disconnect(bus, false);
  dbus_bus_add_match(bus, "type='signal',interface='org.freedesktop.portal.Settings',member='SettingChanged',arg0='org.freedesktop.appearance',arg1='color-scheme'", nullptr);
  return (int64_t)(intptr_t)bus;
}
/* 1 when it prefers dark, 0 when not, -1 when nothing says. */
int32_t kh_scheme_now(int64_t handle) {
  DBusConnection *bus = (DBusConnection *)(intptr_t)handle;
  DBusMessage *ask = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", PLACE, "Read");
  dbus_message_append_args(ask, DBUS_TYPE_STRING, &GROUP, DBUS_TYPE_STRING, &KEY, DBUS_TYPE_INVALID);
  DBusMessage *said = dbus_connection_send_with_reply_and_block(bus, ask, 1000, nullptr);
  dbus_message_unref(ask);
  if (!said) return -1;
  DBusMessageIter at;
  int32_t own = dbus_message_iter_init(said, &at) ? number(at) : -1;
  dbus_message_unref(said);
  return own;
}
/* Waits up to `ms` for a change: 1 to dark, 0 to light, -1 for none, -2 once the bus is gone. */
int32_t kh_scheme_next(int64_t handle, int32_t ms) {
  DBusConnection *bus = (DBusConnection *)(intptr_t)handle;
  DBusMessage *m = dbus_connection_pop_message(bus);
  if (!m) {
    if (!dbus_connection_read_write(bus, ms)) return -2;
    m = dbus_connection_pop_message(bus);
  }
  if (!m) return -1;
  int32_t own = -1;
  DBusMessageIter at;
  if (dbus_message_is_signal(m, PLACE, "SettingChanged") && dbus_message_iter_init(m, &at) && dbus_message_iter_next(&at) && dbus_message_iter_next(&at)) own = number(at);
  dbus_message_unref(m);
  return own;
}
void kh_scheme_close(int64_t handle) {
  DBusConnection *bus = (DBusConnection *)(intptr_t)handle;
  dbus_connection_close(bus);
  dbus_connection_unref(bus);
}
