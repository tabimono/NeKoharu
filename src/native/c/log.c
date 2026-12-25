/* The app's log: what it and its libraries say on stderr, and where it crashed. */
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <signal.h>
#include <windows.h>
extern wchar_t *kh_wide(const char *s, int n);
#define write _write
#else
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

static int own = -1;
/* A line, without a lock or the heap: a crash writes some. */
static void line(const char *text, size_t n) {
  if (own < 0) return;
  char out[1024];
  time_t now = time(nullptr);
  struct tm at;
#ifdef _WIN32
  localtime_s(&at, &now);
#else
  localtime_r(&now, &at);
#endif
  size_t from = strftime(out, sizeof out, "%F %T ", &at);
  if (n > sizeof out - from - 1) n = sizeof out - from - 1;
  memcpy(out + from, text, n);
  out[from + n] = '\n';
  if (write(own, out, (unsigned)(from + n + 1)) < 0) return;
}
void kh_log(const uint8_t *text, size_t n) { line((const char *)text, n); }

#ifdef _WIN32
/* Each return address as its module's name and how far into it. */
static void trace(void) {
  void *at[48];
  int n = RtlCaptureStackBackTrace(0, 48, at, nullptr);
  for (int i = 0; i < n; i++) {
    HMODULE in = nullptr;
    char name[MAX_PATH] = "?", out[MAX_PATH + 40];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, at[i], &in)) GetModuleFileNameA(in, name, sizeof name);
    const char *last = strrchr(name, '\\');
    line(out, (size_t)snprintf(out, sizeof out, "  %s+0x%llx", last ? last + 1 : name, (unsigned long long)((char *)at[i] - (char *)in)));
  }
}
static LONG WINAPI crashed(EXCEPTION_POINTERS *e) {
  char out[96];
  line(out, (size_t)snprintf(out, sizeof out, "crashed: exception 0x%08lx at %p", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress));
  trace();
  return EXCEPTION_CONTINUE_SEARCH;
}
static void aborted(int sig) {
  (void)sig;
  line("crashed: abort", 14);
  trace();
}
#else
static void crashed(int sig) {
  char out[64];
  const char *name = sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT" : sig == SIGILL ? "SIGILL" : sig == SIGFPE ? "SIGFPE" : "SIGBUS";
  line(out, (size_t)snprintf(out, sizeof out, "crashed: %s", name));
  void *at[48];
  backtrace_symbols_fd(at, backtrace(at, 48), own);
  raise(sig); /* The handler is gone by now, so this ends the app as it would have ended. */
}
#endif

/* Logs to the end of `path` from here on, as `name` in its first line. A terminal keeps stderr to itself. */
void kh_log_open(const uint8_t *path, size_t n, const uint8_t *name, size_t name_n) {
  char out[400];
#ifdef _WIN32
  wchar_t *wide = kh_wide((const char *)path, (int)n);
  HANDLE file = CreateFileW(wide, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  free(wide);
  if (file == INVALID_HANDLE_VALUE) return;
  own = _open_osfhandle((intptr_t)file, _O_APPEND | _O_BINARY);
  if (own < 0) return;
  if (!GetConsoleWindow()) {
    /* A program with a window has no stderr of its own until it's given one. */
    if (_fileno(stderr) < 0 && !freopen("NUL", "w", stderr)) return;
    if (_dup2(own, _fileno(stderr)) == 0) setvbuf(stderr, nullptr, _IONBF, 0);
    SetStdHandle(STD_ERROR_HANDLE, file);
  }
  OSVERSIONINFOW v = {.dwOSVersionInfoSize = sizeof v};
  LONG(WINAPI *asked)(OSVERSIONINFOW *) = (LONG(WINAPI *)(OSVERSIONINFOW *))(void *)GetProcAddress(GetModuleHandleW(L"ntdll"), "RtlGetVersion");
  if (asked) asked(&v);
  int len = snprintf(out, sizeof out, "-- %.*s, Windows %lu.%lu.%lu", (int)name_n, (const char *)name, v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
  SetUnhandledExceptionFilter(crashed);
  signal(SIGABRT, aborted);
#else
  char *held = strndup((const char *)path, n);
  own = held ? open(held, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600) : -1;
  free(held);
  if (own < 0) return;
  if (!isatty(2)) dup2(own, 2);
  struct utsname on = {};
  uname(&on);
  int len = snprintf(out, sizeof out, "-- %.*s, %s %s", (int)name_n, (const char *)name, on.sysname, on.release);
  /* Loads what it needs now, not in a crash. */
  void *first[1];
  backtrace(first, 1);
  struct sigaction act = {.sa_handler = crashed, .sa_flags = (int)(SA_RESETHAND | SA_NODEFER)};
  for (size_t i = 0; i < 5; i++) sigaction((int[]){SIGSEGV, SIGABRT, SIGILL, SIGFPE, SIGBUS}[i], &act, nullptr);
#endif
  line(out, (size_t)len < sizeof out ? (size_t)len : sizeof out - 1);
}
