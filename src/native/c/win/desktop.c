/* What the app asks of Windows: the libraries it loads, its file dialog, browser, credential, sleep, and theme. */
#include "../result.h"
#include "dlfcn.h"
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <wincred.h>

char *kh_strndup(const char *s, size_t n) {
  n = strnlen(s, n);
  char *own = malloc(n + 1);
  if (!own) abort();
  memcpy(own, s, n);
  own[n] = 0;
  return own;
}
int kh_asprintf(char **out, const char *format, ...) {
  va_list all, again;
  va_start(all, format);
  va_copy(again, all);
  int n = vsnprintf(nullptr, 0, format, all);
  *out = n < 0 ? nullptr : malloc((size_t)n + 1);
  if (*out) vsnprintf(*out, (size_t)n + 1, format, again);
  va_end(again), va_end(all);
  return *out ? n : -1;
}
wchar_t *kh_wide(const char *s, int n) {
  int len = n ? MultiByteToWideChar(CP_UTF8, 0, s, n, nullptr, 0) : 0;
  wchar_t *own = calloc((size_t)len + 1, sizeof *own);
  if (!own) abort();
  if (len) MultiByteToWideChar(CP_UTF8, 0, s, n, own, len);
  return own;
}
static char *narrow(const wchar_t *s, int n) {
  int len = n ? WideCharToMultiByte(CP_UTF8, 0, s, n, nullptr, 0, nullptr, nullptr) : 0;
  char *own = calloc((size_t)len + 1, 1);
  if (!own) abort();
  if (len) WideCharToMultiByte(CP_UTF8, 0, s, n, own, len, nullptr, nullptr);
  return own;
}
static const char *reason(DWORD code) {
  static _Thread_local char text[512];
  wchar_t said[256];
  DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, said, 256, nullptr);
  while (n && said[n - 1] <= L' ') n--;
  char *own = narrow(said, (int)n);
  snprintf(text, sizeof text, "%s (%#lx)", own, code);
  free(own);
  return text;
}

/* The loader finds a library's folder, where those it needs are, only in a path with backslashes. */
void *dlopen(const char *path, int) {
  wchar_t *own = kh_wide(path, (int)strlen(path));
  for (wchar_t *c = own; *c; c++) if (*c == L'/') *c = L'\\';
  void *library = LoadLibraryExW(own, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  free(own);
  return library;
}
void *dlsym(void *library, const char *name) { return library ? (void *)GetProcAddress(library, name) : nullptr; }
const char *dlerror(void) { return reason(GetLastError()); }

/* How many cores the CPU has, not counting the threads that share one. */
int32_t kh_cores(void) {
  DWORD size = 0;
  GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &size);
  uint8_t *all = malloc(size + 1);
  int32_t n = 0;
  if (all && GetLogicalProcessorInformationEx(RelationProcessorCore, (void *)all, &size))
    for (DWORD at = 0; at < size; at += ((SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *)(all + at))->Size) n++;
  free(all);
  return n ? n : 1;
}

static void put_item(kh_result *r, IShellItem *item) {
  wchar_t *path;
  if (FAILED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path))) return;
  char *own = narrow(path, (int)wcslen(path));
  for (char *c = own; *c; c++) if (*c == '\\') *c = '/';
  kh_put_text(r, own, strlen(own));
  free(own);
  CoTaskMemFree(path);
}
/* `globs` as Windows writes them, `*.png;*.jpg`: it minds no case, which they do as `[pP]`. */
static wchar_t *kinds(const char *globs, size_t n) {
  char *own = malloc(n + 1), *to = own;
  if (!own) abort();
  for (const char *g = globs; g < globs + n; g++) {
    if (*g == '[' && g + 3 < globs + n && g[3] == ']') { *to++ = g[1]; g += 3; }
    else *to++ = *g ? *g : ';';
  }
  if (to > own) to--;
  wchar_t *wide = kh_wide(own, (int)(to - own));
  free(own);
  return wide;
}
/* The paths picked: files of the filter `name`, which has `globs`, or a folder, or the one a new `file` is saved as. None when the
   dialog is canceled. It waits for the user. */
int64_t kh_pick(uint8_t folder, const uint8_t *name, size_t name_n, const uint8_t *globs, size_t globs_n, const uint8_t *file, size_t file_n) {
  kh_result *r = kh_result_new();
  HRESULT began = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE), h;
  IFileDialog *d = nullptr;
  h = CoCreateInstance(file_n ? &CLSID_FileSaveDialog : &CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, file_n ? &IID_IFileSaveDialog : &IID_IFileOpenDialog, (void **)&d);
  if (SUCCEEDED(h)) {
    FILEOPENDIALOGOPTIONS options = 0;
    IFileDialog_GetOptions(d, &options);
    IFileDialog_SetOptions(d, options | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : file_n ? FOS_OVERWRITEPROMPT : FOS_ALLOWMULTISELECT));
    wchar_t *label = kh_wide((const char *)name, (int)name_n), *spec = kinds((const char *)globs, globs_n), *called = kh_wide((const char *)file, (int)file_n);
    COMDLG_FILTERSPEC filter = {label, spec};
    if (!folder) IFileDialog_SetFileTypes(d, 1, &filter);
    if (file_n) {
      const wchar_t *dot = wcsrchr(spec, L'.');
      IFileDialog_SetFileName(d, called);
      if (dot) IFileDialog_SetDefaultExtension(d, dot + 1);
    }
    // Over the app's window, which another thread owns.
    HWND front = GetForegroundWindow();
    DWORD whose = 0;
    GetWindowThreadProcessId(front, &whose);
    h = IFileDialog_Show(d, whose == GetCurrentProcessId() ? front : nullptr);
    IShellItem *one;
    if (SUCCEEDED(h) && (folder || file_n)) {
      if (SUCCEEDED(h = IFileDialog_GetResult(d, &one))) { put_item(r, one); IShellItem_Release(one); }
    } else if (SUCCEEDED(h)) {
      IShellItemArray *all;
      DWORD n = 0;
      if (SUCCEEDED(h = IFileOpenDialog_GetResults((IFileOpenDialog *)d, &all))) {
        IShellItemArray_GetCount(all, &n);
        for (DWORD i = 0; i < n; i++) if (SUCCEEDED(IShellItemArray_GetItemAt(all, i, &one))) { put_item(r, one); IShellItem_Release(one); }
        IShellItemArray_Release(all);
      }
    }
    free(label), free(spec), free(called);
    IFileDialog_Release(d);
  }
  if (FAILED(h) && h != HRESULT_FROM_WIN32(ERROR_CANCELLED)) kh_fail(r, 1, reason((DWORD)h));
  if (SUCCEEDED(began)) CoUninitialize();
  return kh_done(r);
}
void kh_browse(const uint8_t *url, size_t n) {
  wchar_t *own = kh_wide((const char *)url, (int)n);
  HRESULT began = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  ShellExecuteW(nullptr, L"open", own, nullptr, nullptr, SW_SHOWNORMAL);
  if (SUCCEEDED(began)) CoUninitialize();
  free(own);
}

/* The credential, as the `keyring` crate names it and keeps it, in UTF-16. */
static wchar_t *const TARGET = L"secrets.tsurugi";
int64_t kh_keyring_get(void) {
  kh_result *r = kh_result_new();
  CREDENTIALW *held;
  if (!CredReadW(TARGET, CRED_TYPE_GENERIC, 0, &held)) return GetLastError() == ERROR_NOT_FOUND ? kh_done(r) : kh_fail(r, 1, reason(GetLastError()));
  char *own = narrow((wchar_t *)held->CredentialBlob, (int)(held->CredentialBlobSize / 2));
  kh_put_text(r, own, strlen(own));
  SecureZeroMemory(own, strlen(own));
  free(own);
  CredFree(held);
  return kh_done(r);
}
int64_t kh_keyring_set(const uint8_t *text, size_t n) {
  kh_result *r = kh_result_new();
  wchar_t *own = kh_wide((const char *)text, (int)n);
  CREDENTIALW held = {.Type = CRED_TYPE_GENERIC, .TargetName = TARGET, .UserName = L"secrets", .Persist = CRED_PERSIST_ENTERPRISE, .CredentialBlob = (BYTE *)own, .CredentialBlobSize = (DWORD)(wcslen(own) * 2)};
  if (!CredWriteW(&held, 0)) kh_fail(r, 1, reason(GetLastError()));
  SecureZeroMemory(own, held.CredentialBlobSize);
  free(own);
  return kh_done(r);
}

/* What keeps the computer from sleeping by itself for `kh_awake_end`; -1 when nothing does. Handles have 32 bits that count. */
int32_t kh_awake(void) {
  REASON_CONTEXT why = {.Version = POWER_REQUEST_CONTEXT_VERSION, .Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING, .Reason.SimpleReasonString = L"Tsurugi is running models or downloading them"};
  HANDLE held = PowerCreateRequest(&why);
  if (held == INVALID_HANDLE_VALUE) return -1;
  PowerSetRequest(held, PowerRequestSystemRequired);
  return (int32_t)(intptr_t)held;
}
void kh_awake_end(int32_t held) { if (held != -1) CloseHandle((HANDLE)(intptr_t)held); }

/* Whether the desktop's apps are dark, and when that changes. */
typedef struct { HKEY key; HANDLE changed; } scheme;
int64_t kh_scheme_open(void) {
  scheme *s = calloc(1, sizeof *s);
  if (!s) abort();
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_READ, &s->key)) return free(s), 0;
  s->changed = CreateEventW(nullptr, false, false, nullptr);
  RegNotifyChangeKeyValue(s->key, false, REG_NOTIFY_CHANGE_LAST_SET, s->changed, true);
  return (int64_t)(intptr_t)s;
}
int32_t kh_scheme_now(int64_t handle) {
  DWORD light = 1, size = sizeof light;
  if (RegGetValueW(((scheme *)(intptr_t)handle)->key, nullptr, L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size)) return -1;
  return !light;
}
int32_t kh_scheme_next(int64_t handle, int32_t ms) {
  scheme *s = (scheme *)(intptr_t)handle;
  if (WaitForSingleObject(s->changed, (DWORD)ms) != WAIT_OBJECT_0) return -1;
  RegNotifyChangeKeyValue(s->key, false, REG_NOTIFY_CHANGE_LAST_SET, s->changed, true);
  return kh_scheme_now(handle);
}
void kh_scheme_close(int64_t handle) {
  scheme *s = (scheme *)(intptr_t)handle;
  RegCloseKey(s->key);
  CloseHandle(s->changed);
  free(s);
}
