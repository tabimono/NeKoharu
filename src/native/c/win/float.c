/* A pet's window on Windows: a layered one, which Windows blends by the picture's own alpha and passes a click through wherever that
   is 0, so a click hits what shows and nothing else:
   https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#layered-windows
   It lives on the thread that opened it. */
#include "../result.h"
#include <windows.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <stdbool.h>

static const wchar_t *const NAME = L"Tsurugi pet";
typedef struct {
  HWND window;
  HDC context; /* Holds the bitmap, once there's one. */
  HBITMAP bitmap;
  uint8_t *pixels;
  uint32_t w, h;
  RECT covered; /* The part the last picture covers; the rest is clear. */
  bool shown;
} floating;
/* Each time the left button went down on the thread's one window, or up after that, until `kh_float_input` takes them. */
static _Thread_local struct { uint8_t down[64]; int n; } presses;
static void press(bool down) { if (presses.n < 64) presses.down[presses.n++] = down; }

/* The press captures the pointer, so its release comes here from wherever it carried her, and losing it is one too. */
static LRESULT CALLBACK handled(HWND window, UINT message, WPARAM w, LPARAM l) {
  switch (message) {
    case WM_LBUTTONDOWN: press(true); SetCapture(window); return 0;
    case WM_LBUTTONUP: ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED: press(false); return 0;
    case WM_CLOSE: return 0; /* What ends an app closes each of its windows, and she goes with the main one. */
    default: return DefWindowProcW(window, message, w, l);
  }
}
void kh_float_close(int64_t handle) {
  floating *f = (floating *)(intptr_t)handle;
  if (f->window) DestroyWindow(f->window);
  if (f->context) DeleteDC(f->context);
  if (f->bitmap) DeleteObject(f->bitmap);
  free(f);
}
/* A window that stays hidden until the first picture. A tool window stays out of the taskbar and Alt+Tab, and one that doesn't
   activate leaves the keyboard where it was as she's clicked. */
int64_t kh_float_open(void) {
  kh_result *r = kh_result_new();
  floating *f = calloc(1, sizeof *f);
  if (!f) abort();
  HINSTANCE own = GetModuleHandleW(nullptr);
  /* Again, for the next pet, it fails and changes nothing. */
  RegisterClassW(&(WNDCLASSW){.lpfnWndProc = handled, .hInstance = own, .hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW), .lpszClassName = NAME});
  presses.n = 0;
  f->window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, NAME, NAME, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, own, nullptr);
  f->context = CreateCompatibleDC(nullptr);
  if (!f->window || !f->context) { kh_float_close((int64_t)(intptr_t)f); return kh_fail(r, -1, "Windows made no window"); }
  kh_put_i64(r, (int64_t)(intptr_t)f);
  return kh_done(r);
}
/* Whether the pointer's place is known, and it, then a byte for each time its left button went down on her, or up after that. */
int64_t kh_float_input(int64_t) {
  kh_result *r = kh_result_new();
  /* Windows counts a thread that only peeks, and finds nothing, as not responding after five seconds, and puts a copy of the window
     without its alpha in its place. One that waits for input, even for no time, it doesn't. */
  MsgWaitForMultipleObjectsEx(0, nullptr, 0, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
  for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);
  POINT at = {0};
  kh_put_u8(r, GetCursorPos(&at) != 0); /* It fails on a locked desktop. */
  kh_put_f32(r, (float)at.x), kh_put_f32(r, (float)at.y);
  kh_put(r, presses.down, (size_t)presses.n);
  presses.n = 0;
  return kh_done(r);
}

typedef struct { kh_result *r; bool first; } listing;
static BOOL CALLBACK listed(HMONITOR monitor, HDC, LPRECT, LPARAM to) {
  listing *all = (listing *)to;
  MONITORINFO info = {.cbSize = sizeof info};
  UINT dpi = 96, same;
  if (!GetMonitorInfoW(monitor, &info) || all->first != !!(info.dwFlags & MONITORINFOF_PRIMARY)) return true;
  GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &same);
  RECT a = info.rcWork;
  kh_put_f32(all->r, (float)a.left), kh_put_f32(all->r, (float)a.top), kh_put_f32(all->r, (float)(a.right - a.left)), kh_put_f32(all->r, (float)(a.bottom - a.top)), kh_put_f32(all->r, (float)dpi / 96);
  return true;
}
/* The screens, the main one first: each one's work area as x, y, width and height, and its pixels to a logical one. */
int64_t kh_float_screens(int64_t) {
  listing all = {kh_result_new(), true};
  EnumDisplayMonitors(nullptr, nullptr, listed, (LPARAM)&all);
  all.first = false;
  EnumDisplayMonitors(nullptr, nullptr, listed, (LPARAM)&all);
  return kh_done(all.r);
}

/* Whether an app fills the screen she's on, as a film or a game does: Windows keeps a window that's always on top over those too. */
static bool filled(HWND window) {
  QUERY_USER_NOTIFICATION_STATE s;
  return SUCCEEDED(SHQueryUserNotificationState(&s)) && (s == QUNS_BUSY || s == QUNS_RUNNING_D3D_FULL_SCREEN || s == QUNS_PRESENTATION_MODE) &&
         MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) == MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTONULL);
}
/* Shows a picture `w`×`h` large at `x` and `y`, of which the part at `cx` and `cy` has the `pixels`, premultiplied BGRA, and the rest
   is clear. Moved and drawn in one step. */
void kh_float_show(int64_t handle, int32_t x, int32_t y, uint32_t w, uint32_t h, int32_t cx, int32_t cy, uint32_t cw, uint32_t ch, const uint8_t *pixels, size_t n) {
  floating *f = (floating *)(intptr_t)handle;
  if (n < (size_t)cw * ch * 4 || cx < 0 || cy < 0 || cx + cw > w || cy + ch > h) return;
  if (filled(f->window)) {
    if (f->shown) ShowWindow(f->window, SW_HIDE);
    f->shown = false;
    return;
  }
  if (!f->bitmap || f->w != w || f->h != h) {
    /* The first row is the top one of a height below zero. */
    BITMAPINFO info = {.bmiHeader = {.biSize = sizeof info.bmiHeader, .biWidth = (LONG)w, .biHeight = -(LONG)h, .biPlanes = 1, .biBitCount = 32}};
    void *held;
    HBITMAP made = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &held, nullptr, 0);
    if (!made) return;
    SelectObject(f->context, made);
    if (f->bitmap) DeleteObject(f->bitmap);
    f->bitmap = made, f->pixels = held, f->w = w, f->h = h, f->covered = (RECT){0};
  }
  size_t row = (size_t)w * 4;
  for (LONG at = f->covered.top; at < f->covered.bottom; at++) memset(f->pixels + (size_t)at * row + (size_t)f->covered.left * 4, 0, (size_t)(f->covered.right - f->covered.left) * 4);
  for (uint32_t at = 0; at < ch; at++) memcpy(f->pixels + ((size_t)cy + at) * row + (size_t)cx * 4, pixels + (size_t)at * cw * 4, (size_t)cw * 4);
  RECT drawn = {cx, cy, cx + (LONG)cw, cy + (LONG)ch}, changed;
  UnionRect(&changed, &f->covered, &drawn);
  f->covered = drawn;
  POINT place = {x, y}, from = {0};
  SIZE size = {(LONG)w, (LONG)h};
  BLENDFUNCTION blend = {.BlendOp = AC_SRC_OVER, .SourceConstantAlpha = 255, .AlphaFormat = AC_SRC_ALPHA};
  UPDATELAYEREDWINDOWINFO update = {.cbSize = sizeof update, .pptDst = &place, .psize = &size, .hdcSrc = f->context, .pptSrc = &from, .pblend = &blend, .dwFlags = ULW_ALPHA, .prcDirty = &changed};
  if (!UpdateLayeredWindowIndirect(f->window, &update) || f->shown) return;
  /* On top again, as a full-screen app may have gone over it. */
  SetWindowPos(f->window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  f->shown = true;
}
