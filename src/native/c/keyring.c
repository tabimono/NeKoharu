/* The credential the OS keeps for the app, in a Secret Service: GNOME Keyring, KWallet or KeePassXC. It crosses the user's
   session bus unencrypted, as whoever reads that bus could ask the service for it as well. */
#include "result.h"
#include <dbus/dbus.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define SERVICE "org.freedesktop.secrets"
#define ROOT "/org/freedesktop/secrets"

typedef struct { DBusConnection *bus; DBusError error; char session[256]; } ring;

/* `ask`'s answer, which takes as long as the user does to unlock the keyring; none after an error. */
static DBusMessage *answer(ring *k, DBusMessage *ask) {
  DBusMessage *said = dbus_connection_send_with_reply_and_block(k->bus, ask, DBUS_TIMEOUT_INFINITE, &k->error);
  dbus_message_unref(ask);
  return said;
}
static DBusMessage *call(const char *path, const char *type, const char *name) { return dbus_message_new_method_call(SERVICE, path, type, name); }

static bool opened(ring *k) {
  dbus_error_init(&k->error);
  k->bus = dbus_bus_get_private(DBUS_BUS_SESSION, &k->error);
  if (!k->bus) return false;
  dbus_connection_set_exit_on_disconnect(k->bus, false);
  dbus_bus_add_match(k->bus, "type='signal',interface='org.freedesktop.Secret.Prompt',member='Completed'", NULL);
  DBusMessage *ask = call(ROOT, "org.freedesktop.Secret.Service", "OpenSession");
  DBusMessageIter at, held;
  const char *plain = "plain", *none = "", *session;
  dbus_message_iter_init_append(ask, &at);
  dbus_message_iter_append_basic(&at, DBUS_TYPE_STRING, &plain);
  dbus_message_iter_open_container(&at, DBUS_TYPE_VARIANT, "s", &held);
  dbus_message_iter_append_basic(&held, DBUS_TYPE_STRING, &none);
  dbus_message_iter_close_container(&at, &held);
  DBusMessage *said = answer(k, ask);
  if (!said) return false;
  dbus_message_iter_init(said, &at);
  dbus_message_iter_next(&at);
  bool fits = dbus_message_iter_get_arg_type(&at) == DBUS_TYPE_OBJECT_PATH;
  if (fits) { dbus_message_iter_get_basic(&at, &session); fits = strlen(session) < sizeof k->session; }
  if (fits) strcpy(k->session, session);
  dbus_message_unref(said);
  return fits;
}
static void closed(ring *k) {
  if (k->bus) { dbus_connection_close(k->bus); dbus_connection_unref(k->bus); }
  dbus_error_free(&k->error);
}
static int64_t refused(ring *k, kh_result *r, int code) {
  kh_fail(r, code, dbus_error_is_set(&k->error) ? k->error.message : "it gave no answer");
  closed(k);
  return kh_done(r);
}

/* Shows the prompt at `path`, when there is one, and waits until the user is done with it. */
static bool prompted(ring *k, const char *path) {
  if (!strcmp(path, "/")) return true;
  char *own = strdup(path);
  DBusMessage *ask = call(own, "org.freedesktop.Secret.Prompt", "Prompt");
  const char *window = "";
  dbus_message_append_args(ask, DBUS_TYPE_STRING, &window, DBUS_TYPE_INVALID);
  DBusMessage *m = answer(k, ask);
  if (m) dbus_message_unref(m);
  int done = m ? 0 : -1;
  while (!done && dbus_connection_read_write(k->bus, -1)) {
    while (!done && (m = dbus_connection_pop_message(k->bus))) {
      dbus_bool_t dismissed = true;
      if (dbus_message_is_signal(m, "org.freedesktop.Secret.Prompt", "Completed") && dbus_message_has_path(m, own)) {
        dbus_message_get_args(m, NULL, DBUS_TYPE_BOOLEAN, &dismissed, DBUS_TYPE_INVALID);
        done = dismissed ? -1 : 1;
        if (dismissed) dbus_set_error(&k->error, DBUS_ERROR_ACCESS_DENIED, "it stayed locked");
      }
      dbus_message_unref(m);
    }
  }
  free(own);
  return done == 1;
}
static bool unlocked(ring *k, const char *path) {
  DBusMessage *ask = call(ROOT, "org.freedesktop.Secret.Service", "Unlock");
  const char **all = &path;
  dbus_message_append_args(ask, DBUS_TYPE_ARRAY, DBUS_TYPE_OBJECT_PATH, &all, 1, DBUS_TYPE_INVALID);
  DBusMessage *said = answer(k, ask);
  if (!said) return false;
  char **done;
  int n;
  const char *prompt;
  bool fits = dbus_message_get_args(said, &k->error, DBUS_TYPE_ARRAY, DBUS_TYPE_OBJECT_PATH, &done, &n, DBUS_TYPE_OBJECT_PATH, &prompt, DBUS_TYPE_INVALID);
  if (fits) { dbus_free_string_array(done); fits = prompted(k, prompt); }
  dbus_message_unref(said);
  return fits;
}

/* What the credential is found by, as `keyring` names it. */
static void attributes(DBusMessageIter *at) {
  const char *pairs[2][2] = {{"service", "tsurugi"}, {"username", "secrets"}};
  DBusMessageIter all, one;
  dbus_message_iter_open_container(at, DBUS_TYPE_ARRAY, "{ss}", &all);
  for (int i = 0; i < 2; i++) {
    dbus_message_iter_open_container(&all, DBUS_TYPE_DICT_ENTRY, NULL, &one);
    dbus_message_iter_append_basic(&one, DBUS_TYPE_STRING, &pairs[i][0]);
    dbus_message_iter_append_basic(&one, DBUS_TYPE_STRING, &pairs[i][1]);
    dbus_message_iter_close_container(&all, &one);
  }
  dbus_message_iter_close_container(at, &all);
}
static void secret(DBusMessageIter *at, ring *k, const uint8_t *text, size_t n) {
  DBusMessageIter own, bytes;
  const char *session = k->session, *type = "application/octet-stream";
  dbus_message_iter_open_container(at, DBUS_TYPE_STRUCT, NULL, &own);
  dbus_message_iter_append_basic(&own, DBUS_TYPE_OBJECT_PATH, &session);
  dbus_message_iter_open_container(&own, DBUS_TYPE_ARRAY, "y", &bytes);
  dbus_message_iter_close_container(&own, &bytes);
  dbus_message_iter_open_container(&own, DBUS_TYPE_ARRAY, "y", &bytes);
  dbus_message_iter_append_fixed_array(&bytes, DBUS_TYPE_BYTE, &text, (int)n);
  dbus_message_iter_close_container(&own, &bytes);
  dbus_message_iter_append_basic(&own, DBUS_TYPE_STRING, &type);
  dbus_message_iter_close_container(at, &own);
}
/* The credential's item, unlocked, into `item`, which is empty when there's none. */
static bool found(ring *k, char item[256]) {
  DBusMessage *ask = call(ROOT, "org.freedesktop.Secret.Service", "SearchItems");
  DBusMessageIter at;
  dbus_message_iter_init_append(ask, &at);
  attributes(&at);
  DBusMessage *said = answer(k, ask);
  if (!said) return false;
  char **open, **locked;
  int open_n, locked_n;
  item[0] = 0;
  bool fits = dbus_message_get_args(said, &k->error, DBUS_TYPE_ARRAY, DBUS_TYPE_OBJECT_PATH, &open, &open_n, DBUS_TYPE_ARRAY, DBUS_TYPE_OBJECT_PATH, &locked, &locked_n, DBUS_TYPE_INVALID);
  dbus_message_unref(said);
  if (!fits) return false;
  const char *own = open_n ? open[0] : locked_n ? locked[0] : "";
  if (open_n + locked_n > 1) { dbus_set_error(&k->error, DBUS_ERROR_FAILED, "it has more than one key for Tsurugi"); fits = false; }
  else if (strlen(own) < 256) strcpy(item, own);
  if (fits && !open_n && locked_n) fits = unlocked(k, item);
  dbus_free_string_array(open);
  dbus_free_string_array(locked);
  return fits;
}

/* The credential, or nothing when there's none. Code 2 is that there's no service to ask. */
int64_t kh_keyring_get(void) {
  kh_result *r = kh_result_new();
  ring k = {0};
  char item[256];
  if (!opened(&k)) return refused(&k, r, 2);
  if (!found(&k, item)) return refused(&k, r, 1);
  if (item[0]) {
    DBusMessage *ask = call(item, "org.freedesktop.Secret.Item", "GetSecret");
    const char *session = k.session;
    dbus_message_append_args(ask, DBUS_TYPE_OBJECT_PATH, &session, DBUS_TYPE_INVALID);
    DBusMessage *said = answer(&k, ask);
    if (!said) return refused(&k, r, 1);
    DBusMessageIter at, own, bytes;
    const uint8_t *text;
    int n;
    if (!strcmp(dbus_message_get_signature(said), "(oayays)")) {
      dbus_message_iter_init(said, &at);
      dbus_message_iter_recurse(&at, &own);
      dbus_message_iter_next(&own);
      dbus_message_iter_next(&own);
      dbus_message_iter_recurse(&own, &bytes);
      dbus_message_iter_get_fixed_array(&bytes, &text, &n);
      kh_put_text(r, text, (size_t)n);
    }
    dbus_message_unref(said);
  }
  closed(&k);
  return kh_done(r);
}

static void property(DBusMessageIter *all, const char *name, bool labels) {
  DBusMessageIter one, held;
  const char *label = "keyring:secrets@tsurugi";
  dbus_message_iter_open_container(all, DBUS_TYPE_DICT_ENTRY, NULL, &one);
  dbus_message_iter_append_basic(&one, DBUS_TYPE_STRING, &name);
  dbus_message_iter_open_container(&one, DBUS_TYPE_VARIANT, labels ? "s" : "a{ss}", &held);
  if (labels) dbus_message_iter_append_basic(&held, DBUS_TYPE_STRING, &label); else attributes(&held);
  dbus_message_iter_close_container(&one, &held);
  dbus_message_iter_close_container(all, &one);
}
/* Keeps `text` as the credential, in place of the one there is. */
int64_t kh_keyring_set(const uint8_t *text, size_t n) {
  kh_result *r = kh_result_new();
  ring k = {0};
  char item[256];
  if (!opened(&k)) return refused(&k, r, 2);
  if (!found(&k, item)) return refused(&k, r, 1);
  DBusMessage *ask;
  DBusMessageIter at, all;
  if (item[0]) {
    ask = call(item, "org.freedesktop.Secret.Item", "SetSecret");
    dbus_message_iter_init_append(ask, &at);
    secret(&at, &k, text, n);
  } else {
    const char *home = ROOT "/aliases/default";
    dbus_bool_t yes = true;
    if (!unlocked(&k, home)) return refused(&k, r, 1);
    ask = call(home, "org.freedesktop.Secret.Collection", "CreateItem");
    dbus_message_iter_init_append(ask, &at);
    dbus_message_iter_open_container(&at, DBUS_TYPE_ARRAY, "{sv}", &all);
    property(&all, "org.freedesktop.Secret.Item.Label", true);
    property(&all, "org.freedesktop.Secret.Item.Attributes", false);
    dbus_message_iter_close_container(&at, &all);
    secret(&at, &k, text, n);
    dbus_message_iter_append_basic(&at, DBUS_TYPE_BOOLEAN, &yes);
  }
  DBusMessage *said = answer(&k, ask);
  if (!said) return refused(&k, r, 1);
  const char *made, *prompt;
  bool fits = item[0] || (dbus_message_get_args(said, &k.error, DBUS_TYPE_OBJECT_PATH, &made, DBUS_TYPE_OBJECT_PATH, &prompt, DBUS_TYPE_INVALID) && prompted(&k, prompt));
  dbus_message_unref(said);
  if (!fits) return refused(&k, r, 1);
  closed(&k);
  return kh_done(r);
}
