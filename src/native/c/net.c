/* Requests over libcurl, several at once from one thread, and archives over libarchive. */
#define _GNU_SOURCE
#include "result.h"
#include <archive.h>
#include <archive_entry.h>
#include <curl/curl.h>
#include <locale.h>
#include <openssl/evp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>

typedef struct { CURLM *multi; } kh_net;
typedef struct {
  kh_net *net;
  CURL *easy;
  struct curl_slist *headers;
  kh_result *body, *head; /* what came and wasn't taken yet; the last response's headers, name and value a line */
  char *sent, error[CURL_ERROR_SIZE];
  FILE *file;
  int64_t received;
  int state; /* 0 on its way, 1 done, 2 failed on its way, 3 never reached the server */
} kh_request;

static char *terminated(const uint8_t *p, size_t n) {
  char *s = malloc(n + 1);
  if (!s) abort();
  memcpy(s, p, n);
  s[n] = 0;
  return s;
}
#define NET(h) ((kh_net *)(intptr_t)(h))
#define REQ(h) ((kh_request *)(intptr_t)(h))

int64_t kh_net_open(void) {
  curl_global_init(CURL_GLOBAL_DEFAULT);
  kh_net *n = calloc(1, sizeof *n);
  if (!n || !(n->multi = curl_multi_init())) abort();
  return (int64_t)(intptr_t)n;
}
void kh_net_close(int64_t h) { curl_multi_cleanup(NET(h)->multi); free(NET(h)); }

static size_t on_body(char *data, size_t size, size_t n, void *user) {
  kh_request *q = user;
  long status = 0;
  curl_easy_getinfo(q->easy, CURLINFO_RESPONSE_CODE, &status);
  /* An error's page never lands in the file. */
  if (q->file && status < 400) {
    if (fwrite(data, 1, size * n, q->file) != size * n) return 0;
  } else kh_put(q->body, data, size * n);
  q->received += (int64_t)(size * n);
  return size * n;
}
static size_t on_header(char *line, size_t size, size_t n, void *user) {
  kh_request *q = user;
  if (n > 5 && !strncmp(line, "HTTP/", 5)) q->head->len = 0;
  else kh_put(q->head, line, size * n);
  return size * n;
}
/* Where this machine keeps the certificates it trusts, since the libcurl we ship was built for another. */
static void trust(CURL *easy) {
#ifdef __linux__
  static const char *const known[] = {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem", "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem"};
  for (size_t i = 0; i < sizeof known / sizeof *known; i++)
    if (!access(known[i], R_OK)) { curl_easy_setopt(easy, CURLOPT_CAINFO, known[i]); return; }
#else
  curl_easy_setopt(easy, CURLOPT_SSL_OPTIONS, (long)(CURLSSLOPT_NATIVE_CA | CURLSSLOPT_REVOKE_BEST_EFFORT));
#endif
}

/* Sends a request on `net`. `headers` are lines. What comes goes into memory, or with `path` into that file from `offset` on.
   `limit` is how long the whole exchange may take in milliseconds, 0 for any time. `web` takes compressed answers and follows
   none that sends it elsewhere. */
int64_t kh_net_send(int64_t net, const uint8_t *method, size_t method_n, const uint8_t *url, size_t url_n, const uint8_t *headers, size_t headers_n, const uint8_t *body, size_t body_n, const uint8_t *path, size_t path_n, int64_t offset, int64_t limit, uint8_t web) {
  kh_request *q = calloc(1, sizeof *q);
  if (!q || !(q->easy = curl_easy_init())) abort();
  q->net = NET(net);
  q->body = kh_result_new();
  q->head = kh_result_new();
  CURL *e = q->easy;
  if (path_n) {
    char *name = terminated(path, path_n);
    q->file = fopen(name, offset ? "r+b" : "ab");
    if (q->file && !offset) { fclose(q->file); q->file = fopen(name, "r+b"); }
    free(name);
    if (!q->file || fseeko(q->file, offset, SEEK_SET)) { snprintf(q->error, sizeof q->error, "the file can't be written"); q->state = 2; return (int64_t)(intptr_t)q; }
    setvbuf(q->file, NULL, _IOFBF, 256 * 1024);
  }
  char *u = terminated(url, url_n), *m = terminated(method, method_n), *lines = terminated(headers, headers_n);
  curl_easy_setopt(e, CURLOPT_URL, u);
  curl_easy_setopt(e, CURLOPT_PROTOCOLS_STR, "http,https");
  for (char *line = strtok(lines, "\n"); line; line = strtok(NULL, "\n")) q->headers = curl_slist_append(q->headers, line);
  if (!strcmp(m, "HEAD")) curl_easy_setopt(e, CURLOPT_NOBODY, 1L);
  else if (strcmp(m, "GET")) {
    q->sent = terminated(body, body_n);
    curl_easy_setopt(e, CURLOPT_POST, 1L);
    curl_easy_setopt(e, CURLOPT_POSTFIELDS, q->sent);
    curl_easy_setopt(e, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body_n);
    curl_easy_setopt(e, CURLOPT_CUSTOMREQUEST, m);
    q->headers = curl_slist_append(q->headers, "Expect:");
  }
  curl_easy_setopt(e, CURLOPT_HTTPHEADER, q->headers);
  curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, web ? 0L : 1L);
  if (web) curl_easy_setopt(e, CURLOPT_ACCEPT_ENCODING, "");
  curl_easy_setopt(e, CURLOPT_MAXREDIRS, 10L);
  curl_easy_setopt(e, CURLOPT_CONNECTTIMEOUT, 20L);
  curl_easy_setopt(e, CURLOPT_TIMEOUT_MS, (long)limit);
  curl_easy_setopt(e, CURLOPT_TCP_KEEPALIVE, 1L);
  curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(e, CURLOPT_ERRORBUFFER, q->error);
  curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, on_body);
  curl_easy_setopt(e, CURLOPT_WRITEDATA, q);
  curl_easy_setopt(e, CURLOPT_HEADERFUNCTION, on_header);
  curl_easy_setopt(e, CURLOPT_HEADERDATA, q);
  curl_easy_setopt(e, CURLOPT_PRIVATE, q);
  trust(e);
  free(u); free(m); free(lines);
  if (curl_multi_add_handle(q->net->multi, e)) { snprintf(q->error, sizeof q->error, "the request can't be sent"); q->state = 2; }
  return (int64_t)(intptr_t)q;
}
/* Moves every request on, waiting up to `ms` for something to come. */
void kh_net_wait(int64_t h, int32_t ms) {
  CURLM *multi = NET(h)->multi;
  int running, left;
  curl_multi_poll(multi, NULL, 0, ms, NULL);
  curl_multi_perform(multi, &running);
  for (CURLMsg *m; (m = curl_multi_info_read(multi, &left));) {
    if (m->msg != CURLMSG_DONE) continue;
    kh_request *q;
    CURLcode code = m->data.result;
    curl_easy_getinfo(m->easy_handle, CURLINFO_PRIVATE, &q);
    curl_off_t sent = 0;
    curl_easy_getinfo(m->easy_handle, CURLINFO_PRETRANSFER_TIME_T, &sent);
    q->state = !code ? 1 : sent ? 2 : 3;
    if (code && !q->error[0]) snprintf(q->error, sizeof q->error, "%s", curl_easy_strerror(code));
    if (q->file && fflush(q->file)) { q->state = 2; snprintf(q->error, sizeof q->error, "the file can't be written"); }
  }
}
int32_t kh_net_state(int64_t h) { return REQ(h)->state; }
int32_t kh_net_status(int64_t h) { long s = 0; curl_easy_getinfo(REQ(h)->easy, CURLINFO_RESPONSE_CODE, &s); return (int32_t)s; }
int64_t kh_net_received(int64_t h) { return REQ(h)->received; }
/* What came since the last call. */
int64_t kh_net_take(int64_t h) {
  kh_result *r = REQ(h)->body;
  REQ(h)->body = kh_result_new();
  return kh_done(r);
}
int64_t kh_net_headers(int64_t h) { kh_result *r = kh_result_new(); kh_put(r, REQ(h)->head->data, REQ(h)->head->len); return kh_done(r); }
int64_t kh_net_error(int64_t h) { kh_result *r = kh_result_new(); kh_put(r, REQ(h)->error, strlen(REQ(h)->error)); return kh_done(r); }
/* A date as HTTP writes one, in seconds since 1970, or -1. */
int64_t kh_net_date(const uint8_t *p, size_t n) {
  char *s = terminated(p, n);
  time_t t = curl_getdate(s, NULL);
  free(s);
  return t;
}
/* Ends a request, whether it's done or not. */
void kh_net_end(int64_t h) {
  kh_request *q = REQ(h);
  curl_multi_remove_handle(q->net->multi, q->easy);
  curl_easy_cleanup(q->easy);
  curl_slist_free_all(q->headers);
  if (q->file) fclose(q->file);
  free(q->sent);
  kh_res_free(kh_done(q->body));
  kh_res_free(kh_done(q->head));
  free(q);
}

/* An archive's files, one after another: its next file's name, or nothing after the last. */
int64_t kh_archive_open(const uint8_t *path, size_t n) {
  struct archive *a = archive_read_new();
  archive_read_support_filter_all(a);
  archive_read_support_format_all(a);
  char *name = terminated(path, n);
  int code = archive_read_open_filename(a, name, 1 << 20);
  free(name);
  kh_result *r = kh_result_new();
  if (code != ARCHIVE_OK) { kh_fail(r, 1, archive_error_string(a) ? archive_error_string(a) : "the archive can't be read"); archive_read_free(a); return kh_done(r); }
  kh_put_i64(r, (int64_t)(intptr_t)a);
  return kh_done(r);
}
/* Whether the file `next` came to is a program. */
static _Thread_local bool runs;
int64_t kh_archive_next(int64_t h) {
  struct archive *a = (struct archive *)(intptr_t)h;
  kh_result *r = kh_result_new();
  struct archive_entry *e;
  /* A name past ASCII is only read in a locale that has its letters. */
#ifndef _WIN32
  static _Atomic(locale_t) letters;
  if (!letters) letters = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
  locale_t had = letters ? uselocale(letters) : (locale_t)0;
#endif
  int code;
  const char *name = NULL, *link = NULL;
  do {
    code = archive_read_next_header(a, &e);
    if (code == ARCHIVE_EOF || code < ARCHIVE_WARN) break;
    name = archive_entry_pathname_utf8(e);
    if (!name) name = archive_entry_pathname(e);
    link = archive_entry_symlink(e);
  } while (!name || !(archive_entry_filetype(e) == AE_IFREG || link));
#ifndef _WIN32
  if (had) uselocale(had);
#endif
  if (code < ARCHIVE_WARN) return kh_fail(r, 1, archive_error_string(a) ? archive_error_string(a) : "the archive is damaged");
  if (code == ARCHIVE_EOF) return kh_done(r);
  runs = archive_entry_perm(e) & 0100;
  kh_put_text(r, name, strlen(name));
  kh_put_text(r, link ? link : "", link ? strlen(link) : 0);
  return kh_done(r);
}
/* The file `next` came to, whole, or written at `path`. */
int64_t kh_archive_read(int64_t h, const uint8_t *path, size_t n) {
  struct archive *a = (struct archive *)(intptr_t)h;
  kh_result *r = kh_result_new();
  FILE *out = NULL;
  if (n) {
    char *name = terminated(path, n);
    out = fopen(name, "wb");
    free(name);
    if (!out) return kh_fail(r, 1, "the file can't be written");
#ifndef _WIN32
    if (runs) fchmod(fileno(out), 0755);
#endif
  }
  static const size_t LUMP = 1 << 18;
  char *lump = malloc(LUMP);
  if (!lump) abort();
  la_ssize_t got;
  bool written = true;
  while (written && (got = archive_read_data(a, lump, LUMP)) > 0) {
    if (out) written = fwrite(lump, 1, (size_t)got, out) == (size_t)got; else kh_put(r, lump, (size_t)got);
  }
  free(lump);
  if (out && fclose(out)) written = false;
  if (!written) return kh_fail(r, 1, "the file can't be written");
  if (got < 0) return kh_fail(r, 1, archive_error_string(a) ? archive_error_string(a) : "the archive is damaged");
  return kh_done(r);
}
void kh_archive_close(int64_t h) { archive_read_free((struct archive *)(intptr_t)h); }
/* Every file of an archive in memory, its name and then what it holds. */
int64_t kh_archive_files(const uint8_t *bytes, size_t n) {
  kh_result *r = kh_result_new();
  struct archive *a = archive_read_new();
  archive_read_support_filter_all(a);
  archive_read_support_format_all(a);
  struct archive_entry *e;
  int code = archive_read_open_memory(a, bytes, n);
  while (code >= ARCHIVE_WARN && (code = archive_read_next_header(a, &e)) >= ARCHIVE_WARN && code != ARCHIVE_EOF) {
    const char *name = archive_entry_pathname(e);
    kh_result *own = kh_result_new();
    char lump[1 << 14];
    la_ssize_t got;
    while ((got = archive_read_data(a, lump, sizeof lump)) > 0) kh_put(own, lump, (size_t)got);
    if (got < 0) code = ARCHIVE_FATAL;
    kh_put_text(r, name ? name : "", name ? strlen(name) : 0);
    kh_put_text(r, own->data, own->len);
    kh_res_free(kh_done(own));
  }
  if (code < ARCHIVE_WARN) { r->len = 0; kh_fail(r, 1, archive_error_string(a) ? archive_error_string(a) : "the archive is damaged"); }
  archive_read_free(a);
  return kh_done(r);
}
/* What AES-128-GCM sealed under an IV of any length, or a failure when it's not what was sealed. Blood's takes 12 bytes. */
int64_t kh_gcm_open(const uint8_t *key, size_t key_n, const uint8_t *iv, size_t iv_n, const uint8_t *aad, size_t aad_n, const uint8_t *sealed, size_t n) {
  kh_result *r = kh_result_new();
  EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
  uint8_t *out = malloc(n + 1);
  if (!c || !out) abort();
  int got = 0, rest = 0;
  bool own = key_n == 16 && n >= 16 && n < INT32_MAX && EVP_DecryptInit_ex(c, EVP_aes_128_gcm(), NULL, NULL, NULL) == 1 &&
             EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, (int)iv_n, NULL) == 1 && EVP_DecryptInit_ex(c, NULL, NULL, key, iv) == 1 &&
             EVP_DecryptUpdate(c, NULL, &rest, aad, (int)aad_n) == 1 && EVP_DecryptUpdate(c, out, &got, sealed, (int)(n - 16)) == 1 &&
             EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, (void *)(sealed + n - 16)) == 1 && EVP_DecryptFinal_ex(c, out + got, &rest) == 1;
  if (own) kh_put(r, out, (size_t)(got + rest)); else kh_fail(r, 1, "it isn't what was sealed");
  EVP_CIPHER_CTX_free(c);
  free(out);
  return kh_done(r);
}

/* A WebSocket to a program on this machine. */
int64_t kh_ws_open(const uint8_t *url, size_t n) {
  kh_result *r = kh_result_new();
  CURL *easy = curl_easy_init();
  if (!easy) abort();
  char *own = terminated(url, n);
  curl_easy_setopt(easy, CURLOPT_URL, own);
  free(own);
  curl_easy_setopt(easy, CURLOPT_CONNECT_ONLY, 2L);
  curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(easy, CURLOPT_PROXY, "");
  curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, 10000L);
  CURLcode code = curl_easy_perform(easy);
  if (code) {
    curl_easy_cleanup(easy);
    return kh_fail(r, 1, curl_easy_strerror(code));
  }
  kh_put_i64(r, (int64_t)(intptr_t)easy);
  return kh_done(r);
}
/* Waits up to `ms` for the socket to have something to read, or room to write. */
static bool ws_ready(CURL *easy, bool write, int ms) {
  curl_socket_t s = CURL_SOCKET_BAD;
  curl_easy_getinfo(easy, CURLINFO_ACTIVESOCKET, &s);
  if (s == CURL_SOCKET_BAD) return false;
  fd_set set;
  FD_ZERO(&set);
  FD_SET(s, &set);
  struct timeval t = {ms / 1000, ms % 1000 * 1000};
  return select((int)s + 1, write ? NULL : &set, write ? &set : NULL, NULL, &t) > 0;
}
/* Sends a text; whether it went. */
uint8_t kh_ws_say(int64_t h, const uint8_t *text, size_t n) {
  CURL *easy = (CURL *)(intptr_t)h;
  size_t done = 0;
  for (;;) {
    size_t sent = 0;
    CURLcode code = curl_ws_send(easy, text + done, n - done, &sent, 0, CURLWS_TEXT);
    done += sent;
    if (!code && done >= n) return 1;
    if (code && code != CURLE_AGAIN) return 0;
    if (code && !ws_ready(easy, true, 5000)) return 0;
  }
}
/* The next text that comes, or nothing within `ms`; it fails once the other side is gone. */
int64_t kh_ws_hear(int64_t h, int32_t ms) {
  CURL *easy = (CURL *)(intptr_t)h;
  kh_result *r = kh_result_new();
  char part[16384];
  bool begun = false;
  for (;;) {
    size_t got = 0;
    const struct curl_ws_frame *meta = NULL;
    CURLcode code = curl_ws_recv(easy, part, sizeof part, &got, &meta);
    if (code == CURLE_AGAIN) {
      /* The rest of a text that has begun is on its way. */
      if (ws_ready(easy, false, begun ? 5000 : ms)) continue;
      return begun ? kh_fail(r, 2, "the text broke off") : kh_done(r);
    }
    if (code) return kh_fail(r, 1, curl_easy_strerror(code));
    if (meta->flags & CURLWS_CLOSE) return kh_fail(r, 1, "closed");
    if (!(meta->flags & CURLWS_TEXT)) continue;
    kh_put(r, part, got);
    begun = true;
    if (!meta->bytesleft && !(meta->flags & CURLWS_CONT)) return kh_done(r);
  }
}
void kh_ws_close(int64_t h) { curl_easy_cleanup((CURL *)(intptr_t)h); }
