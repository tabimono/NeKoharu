/* The threads of C11 our sources use: Microsoft's need a library of their own beside the program. */
#pragma once
#include <process.h>
#include <stdint.h>
#include <stdlib.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
typedef HANDLE thrd_t;
enum { thrd_success, thrd_error };
typedef struct { int (*run)(void *); void *with; } kh_thread;
static unsigned __stdcall kh_run(void *given) {
  kh_thread t = *(kh_thread *)given;
  free(given);
  return (unsigned)t.run(t.with);
}
static int thrd_create(thrd_t *at, int (*run)(void *), void *with) {
  kh_thread *t = malloc(sizeof *t);
  if (!t) return thrd_error;
  *t = (kh_thread){run, with};
  *at = (HANDLE)_beginthreadex(nullptr, 0, kh_run, t, 0, nullptr);
  if (!*at) free(t);
  return *at ? thrd_success : thrd_error;
}
static void thrd_join(thrd_t at, void *out) {
  (void)out;
  WaitForSingleObject(at, INFINITE);
  CloseHandle(at);
}
