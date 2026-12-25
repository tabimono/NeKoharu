/* The desktop's file dialog, by the XDG portal: https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.FileChooser.html */
#include "result.h"
#include <dbus/dbus.h>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void option(DBusMessageIter *all, const char *key, const char *type, int code, const void *value) {
  DBusMessageIter one, held;
  dbus_message_iter_open_container(all, DBUS_TYPE_DICT_ENTRY, NULL, &one);
  dbus_message_iter_append_basic(&one, DBUS_TYPE_STRING, &key);
  dbus_message_iter_open_container(&one, DBUS_TYPE_VARIANT, type, &held);
  dbus_message_iter_append_basic(&held, code, value);
  dbus_message_iter_close_container(&one, &held);
  dbus_message_iter_close_container(all, &one);
}
/* One filter of `globs`, each ended by a zero, in either case. */
static void filters(DBusMessageIter *all, const char *name, const char *globs, size_t n) {
  DBusMessageIter one, held, list, own, rules, rule;
  const char *key = "filters";
  dbus_message_iter_open_container(all, DBUS_TYPE_DICT_ENTRY, NULL, &one);
  dbus_message_iter_append_basic(&one, DBUS_TYPE_STRING, &key);
  dbus_message_iter_open_container(&one, DBUS_TYPE_VARIANT, "a(sa(us))", &held);
  dbus_message_iter_open_container(&held, DBUS_TYPE_ARRAY, "(sa(us))", &list);
  dbus_message_iter_open_container(&list, DBUS_TYPE_STRUCT, NULL, &own);
  dbus_message_iter_append_basic(&own, DBUS_TYPE_STRING, &name);
  dbus_message_iter_open_container(&own, DBUS_TYPE_ARRAY, "(us)", &rules);
  for (const char *g = globs; g < globs + n; g += strlen(g) + 1) {
    dbus_uint32_t kind = 0;
    dbus_message_iter_open_container(&rules, DBUS_TYPE_STRUCT, NULL, &rule);
    dbus_message_iter_append_basic(&rule, DBUS_TYPE_UINT32, &kind);
    dbus_message_iter_append_basic(&rule, DBUS_TYPE_STRING, &g);
    dbus_message_iter_close_container(&rules, &rule);
  }
  dbus_message_iter_close_container(&own, &rules);
  dbus_message_iter_close_container(&list, &own);
  dbus_message_iter_close_container(&held, &list);
  dbus_message_iter_close_container(&one, &held);
  dbus_message_iter_close_container(all, &one);
}
static int digit(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
/* A `file://` address's path. */
static void put_path(kh_result *r, const char *uri) {
  if (strncmp(uri, "file://", 7) || !(uri = strchr(uri + 7, '/'))) return;
  char *path = malloc(strlen(uri) + 1), *to = path;
  if (!path) abort();
  while (*uri) {
    if (*uri == '%' && digit(uri[1]) >= 0 && digit(uri[2]) >= 0) { *to++ = (char)(digit(uri[1]) << 4 | digit(uri[2])); uri += 3; } else *to++ = *uri++;
  }
  kh_put_text(r, path, (size_t)(to - path));
  free(path);
}
static void answered(kh_result *r, DBusMessage *m) {
  DBusMessageIter at, all, one, held, uri;
  dbus_uint32_t code = 1;
  const char *text;
  if (!dbus_message_iter_init(m, &at) || dbus_message_iter_get_arg_type(&at) != DBUS_TYPE_UINT32) return;
  dbus_message_iter_get_basic(&at, &code);
  if (code || !dbus_message_iter_next(&at) || dbus_message_iter_get_arg_type(&at) != DBUS_TYPE_ARRAY) return;
  for (dbus_message_iter_recurse(&at, &all); dbus_message_iter_get_arg_type(&all) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&all)) {
    dbus_message_iter_recurse(&all, &one);
    dbus_message_iter_get_basic(&one, &text);
    if (strcmp(text, "uris")) continue;
    dbus_message_iter_next(&one);
    dbus_message_iter_recurse(&one, &held);
    if (dbus_message_iter_get_arg_type(&held) != DBUS_TYPE_ARRAY) continue;
    for (dbus_message_iter_recurse(&held, &uri); dbus_message_iter_get_arg_type(&uri) == DBUS_TYPE_STRING; dbus_message_iter_next(&uri)) {
      dbus_message_iter_get_basic(&uri, &text);
      put_path(r, text);
    }
  }
}

/* The paths picked: files of the filter `name`, which has `globs`, or a folder, or the one a new `file` is
   saved as. None when the dialog is canceled. It waits for
   the user. */
int64_t kh_pick(uint8_t folder, const uint8_t *name, size_t name_n, const uint8_t *globs, size_t globs_n, const uint8_t *file, size_t file_n) {
  kh_result *r = kh_result_new();
  DBusError e = DBUS_ERROR_INIT;
  DBusConnection *bus = dbus_bus_get_private(DBUS_BUS_SESSION, &e);
  if (!bus) { kh_fail(r, 1, e.message); dbus_error_free(&e); return kh_done(r); }
  dbus_connection_set_exit_on_disconnect(bus, false);
  dbus_bus_add_match(bus, "type='signal',interface='org.freedesktop.portal.Request',member='Response'", NULL);
  DBusMessage *ask = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser", file_n ? "SaveFile" : "OpenFile");
  DBusMessageIter at, all;
  char token[32], filter[64], *called = strndup((const char *)file, file_n);
  const char *none = "", *own = token;
  dbus_bool_t yes = true;
  snprintf(token, sizeof token, "tsurugi%d", (int)getpid());
  snprintf(filter, sizeof filter, "%.*s", (int)name_n, (const char *)name);
  dbus_message_iter_init_append(ask, &at);
  dbus_message_iter_append_basic(&at, DBUS_TYPE_STRING, &none);
  dbus_message_iter_append_basic(&at, DBUS_TYPE_STRING, &none);
  dbus_message_iter_open_container(&at, DBUS_TYPE_ARRAY, "{sv}", &all);
  option(&all, "handle_token", "s", DBUS_TYPE_STRING, &own);
  if (file_n) option(&all, "current_name", "s", DBUS_TYPE_STRING, &called);
  else option(&all, folder ? "directory" : "multiple", "b", DBUS_TYPE_BOOLEAN, &yes);
  if (!folder) filters(&all, filter, (const char *)globs, globs_n);
  dbus_message_iter_close_container(&at, &all);
  free(called);
  DBusMessage *said = dbus_connection_send_with_reply_and_block(bus, ask, 30000, &e);
  dbus_message_unref(ask);
  char *handle = NULL;
  if (said) {
    const char *path;
    if (dbus_message_get_args(said, &e, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID)) handle = strdup(path);
    dbus_message_unref(said);
  }
  if (!handle) { kh_fail(r, 1, dbus_error_is_set(&e) ? e.message : "the file dialog can't open"); dbus_error_free(&e); }
  while (handle && dbus_connection_read_write(bus, -1)) {
    DBusMessage *m;
    while (handle && (m = dbus_connection_pop_message(bus))) {
      if (dbus_message_is_signal(m, "org.freedesktop.portal.Request", "Response") && dbus_message_has_path(m, handle)) {
        answered(r, m);
        free(handle);
        handle = NULL;
      }
      dbus_message_unref(m);
    }
  }
  free(handle);
  dbus_connection_close(bus);
  dbus_connection_unref(bus);
  return kh_done(r);
}

static void *reap(void *pid) { waitpid((pid_t)(intptr_t)pid, NULL, 0); return NULL; }
void kh_browse(const unsigned char *url, uint64_t n) {
  extern char **environ;
  char *own = strndup((const char *)url, n), *args[] = {"xdg-open", own, NULL};
  posix_spawn_file_actions_t quiet;
  posix_spawn_file_actions_init(&quiet);
  for (int fd = 0; fd < 3; fd++) posix_spawn_file_actions_addopen(&quiet, fd, "/dev/null", O_RDWR, 0);
  pid_t pid;
  pthread_t waits;
  if (!posix_spawnp(&pid, args[0], &quiet, NULL, args, environ) && !pthread_create(&waits, NULL, reap, (void *)(intptr_t)pid)) pthread_detach(waits);
  posix_spawn_file_actions_destroy(&quiet);
  free(own);
}
