#pragma once
enum { RTLD_NOW, RTLD_LOCAL = 0, RTLD_GLOBAL = 0 }; /* Windows finds a symbol only in the library asked. */
void *dlopen(const char *path, int);
void *dlsym(void *library, const char *name);
const char *dlerror(void);
