/* SQLite: a statement runs to the end and returns all its rows at once. Its owner in Blood, the open
 * project, writes; the threads that share it only read, and find it closed once the owner closes it. */
#include "result.h"
#include <pthread.h>
#include <sqlite3.h>
#include <stdlib.h>
#include <string.h>

#define CACHE 32
typedef struct { char *sql; size_t n; sqlite3_stmt *stmt; uint64_t used; } cached;
typedef struct { sqlite3 *db; cached cache[CACHE]; uint64_t clock; pthread_mutex_t lock; int holders; } kh_db;
static kh_db *dbh(int64_t h) { return (kh_db *)(intptr_t)h; }

static char *text_of(const uint8_t *s, size_t n) {
  char *out = malloc(n + 1);
  if (!out) abort();
  if (n) memcpy(out, s, n);
  out[n] = 0;
  return out;
}

/* The database's handle as an i64, or a failure. With `create` the file must not exist. */
int64_t kh_db_open(const uint8_t *path, size_t n, uint8_t create) {
  kh_result *r = kh_result_new();
  char *name = text_of(path, n);
  kh_db *d = calloc(1, sizeof *d);
  if (!d) abort();
  int rc = sqlite3_open_v2(name, &d->db, SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0), NULL);
  free(name);
  if (rc != SQLITE_OK) {
    kh_fail(r, rc, d->db ? sqlite3_errmsg(d->db) : "out of memory");
    sqlite3_close(d->db);
    free(d);
    return kh_done(r);
  }
  sqlite3_extended_result_codes(d->db, 1);
  pthread_mutex_init(&d->lock, NULL);
  d->holders = 1;
  kh_put_i64(r, (int64_t)(intptr_t)d);
  return kh_done(r);
}
void kh_db_share(int64_t h) {
  kh_db *d = dbh(h);
  pthread_mutex_lock(&d->lock);
  d->holders++;
  pthread_mutex_unlock(&d->lock);
}
void kh_db_leave(int64_t h) {
  kh_db *d = dbh(h);
  pthread_mutex_lock(&d->lock);
  int left = --d->holders;
  pthread_mutex_unlock(&d->lock);
  if (left) return;
  pthread_mutex_destroy(&d->lock);
  free(d);
}
/* Closes the file for everyone who shares it. */
void kh_db_close(int64_t h) {
  kh_db *d = dbh(h);
  pthread_mutex_lock(&d->lock);
  for (int i = 0; i < CACHE; i++) { sqlite3_finalize(d->cache[i].stmt); free(d->cache[i].sql); }
  sqlite3_close(d->db);
  d->db = NULL;
  pthread_mutex_unlock(&d->lock);
  kh_db_leave(h);
}

static int prepare(kh_db *d, const char *sql, size_t n, sqlite3_stmt **out) {
  int victim = 0;
  for (int i = 0; i < CACHE; i++) {
    cached *c = &d->cache[i];
    if (c->stmt && c->n == n && !memcmp(c->sql, sql, n)) { c->used = ++d->clock; *out = c->stmt; return SQLITE_OK; }
    if (c->used < d->cache[victim].used) victim = i;
  }
  int rc = sqlite3_prepare_v3(d->db, sql, (int)n, SQLITE_PREPARE_PERSISTENT, out, NULL);
  if (rc != SQLITE_OK) return rc;
  if (!*out) return SQLITE_MISUSE;
  cached *c = &d->cache[victim];
  sqlite3_finalize(c->stmt);
  free(c->sql);
  *c = (cached){ text_of((const uint8_t *)sql, n), n, *out, ++d->clock };
  return SQLITE_OK;
}

/* Each parameter is a tag (0 null, 1 integer, 3 text, 4 blob), then 8 bytes, or a u32 length and that many. */
static int bind_all(sqlite3_stmt *st, const uint8_t *p, size_t n) {
  size_t at = 0;
  int i = 0;
  while (at < n) {
    uint8_t tag = p[at++];
    int rc;
    i++;
    if (tag == 0) rc = sqlite3_bind_null(st, i);
    else if (tag == 1) {
      int64_t v;
      if (n - at < 8) return SQLITE_MISUSE;
      memcpy(&v, p + at, 8); at += 8;
      rc = sqlite3_bind_int64(st, i, v);
    } else {
      uint32_t len;
      if (n - at < 4) return SQLITE_MISUSE;
      memcpy(&len, p + at, 4); at += 4;
      if (n - at < len) return SQLITE_MISUSE;
      rc = tag == 3 ? sqlite3_bind_text(st, i, (const char *)p + at, (int)len, SQLITE_STATIC)
                    : sqlite3_bind_blob(st, i, len ? (const void *)(p + at) : "", (int)len, SQLITE_STATIC);
      at += len;
    }
    if (rc != SQLITE_OK) return rc;
  }
  return i == sqlite3_bind_parameter_count(st) ? SQLITE_OK : SQLITE_RANGE;
}

static void put_cell(kh_result *r, sqlite3_stmt *st, int c) {
  switch (sqlite3_column_type(st, c)) {
    case SQLITE_INTEGER: kh_put_u8(r, 1); kh_put_i64(r, sqlite3_column_int64(st, c)); break;
    case SQLITE_FLOAT:
    case SQLITE_TEXT: { const void *t = sqlite3_column_text(st, c); kh_put_u8(r, 3); kh_put_text(r, t, (size_t)sqlite3_column_bytes(st, c)); break; }
    case SQLITE_BLOB: { const void *b = sqlite3_column_blob(st, c); kh_put_u8(r, 4); kh_put_text(r, b, (size_t)sqlite3_column_bytes(st, c)); break; }
    default: kh_put_u8(r, 0);
  }
}

/* Payload: u32 columns, their names, then per row a 1 byte and its cells, and a 0 byte at the end. */
static int64_t run(kh_db *d, const uint8_t *sql, size_t sql_n, const uint8_t *params, size_t params_n) {
  kh_result *r = kh_result_new();
  if (!d->db) return kh_fail(r, SQLITE_MISUSE, "the project is closed");
  sqlite3_stmt *st = NULL;
  int rc = prepare(d, (const char *)sql, sql_n, &st);
  if (rc != SQLITE_OK) return kh_fail(r, rc, sqlite3_errmsg(d->db));
  rc = bind_all(st, params, params_n);
  if (rc != SQLITE_OK) kh_fail(r, rc, "wrong parameters");
  else {
    int started = 0, cols = 0;
    for (;;) {
      rc = sqlite3_step(st);
      if (rc != SQLITE_ROW && rc != SQLITE_DONE) break;
      if (!started) { /* After the first step, so that a schema change is already picked up. */
        started = 1;
        cols = sqlite3_column_count(st);
        kh_put_u32(r, (uint32_t)cols);
        for (int c = 0; c < cols; c++) { const char *name = sqlite3_column_name(st, c); kh_put_text(r, name, strlen(name)); }
      }
      if (rc == SQLITE_DONE) break;
      kh_put_u8(r, 1);
      for (int c = 0; c < cols; c++) put_cell(r, st, c);
    }
    if (rc == SQLITE_DONE) kh_put_u8(r, 0);
    else kh_fail(r, rc, sqlite3_errmsg(d->db));
  }
  sqlite3_reset(st);
  sqlite3_clear_bindings(st);
  return kh_done(r);
}

int64_t kh_db_run(int64_t h, const uint8_t *sql, size_t sql_n, const uint8_t *params, size_t params_n) {
  kh_db *d = dbh(h);
  pthread_mutex_lock(&d->lock);
  int64_t out = run(d, sql, sql_n, params, params_n);
  pthread_mutex_unlock(&d->lock);
  return out;
}

int64_t kh_db_script(int64_t h, const uint8_t *sql, size_t n) {
  kh_db *d = dbh(h);
  kh_result *r = kh_result_new();
  char *text = text_of(sql, n);
  pthread_mutex_lock(&d->lock);
  int rc = sqlite3_exec(d->db, text, NULL, NULL, NULL);
  if (rc != SQLITE_OK) kh_fail(r, rc, sqlite3_errmsg(d->db));
  pthread_mutex_unlock(&d->lock);
  free(text);
  return kh_done(r);
}
