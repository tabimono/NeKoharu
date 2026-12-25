/* What our C sources use of POSIX, for Windows; `result.h` includes it. */
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#define strndup kh_strndup
#define asprintf kh_asprintf
#define fseeko _fseeki64
char *kh_strndup(const char *s, size_t n);
int kh_asprintf(char **out, const char *format, ...);
/* `s` in UTF-16, all of it, or `n` bytes. */
wchar_t *kh_wide(const char *s, int n);
