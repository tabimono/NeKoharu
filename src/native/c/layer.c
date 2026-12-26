/* A pet's place on Wayland: a see-through surface over each screen's work area, in the layer over the windows and under a full-screen
   one. It's no window, so it has no frame, title, shadow or blur, no workspace, and no place in a list of windows. It takes the
   pointer only where her picture shows, and doesn't move while the pointer drags her, so her place under it is exact.

   Wayland tells no screen's place in pixels: here a screen starts at its logical place times the largest scale, so screens of unlike
   scales don't overlap. */
#define _GNU_SOURCE
#include "layer.h"
#include <linux/input-event-codes.h>
#include <math.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

/* `ui` has these too, in the same program. */
#define wp_viewport_interface kh_viewport_interface
#define wp_viewporter_interface kh_viewporter_interface
#define wp_fractional_scale_v1_interface kh_fractional_scale_interface
#define wp_fractional_scale_manager_v1_interface kh_fractional_scale_manager_interface
#define wp_cursor_shape_device_v1_interface kh_cursor_shape_device_interface
#define wp_cursor_shape_manager_v1_interface kh_cursor_shape_manager_interface
#define zwlr_layer_shell_v1_interface kh_layer_shell_interface
#define zwlr_layer_surface_v1_interface kh_layer_surface_interface
#define xdg_popup_interface kh_popup_interface
#define zwp_tablet_tool_v2_interface kh_tablet_tool_interface
#include "../../../vendor/ui/linux/third_party/viewporter-client-protocol.h"
#include "../../../vendor/ui/linux/third_party/viewporter-protocol.c"
#undef WL_PRIVATE
#include "../../../vendor/ui/linux/third_party/fractional-scale-v1-client-protocol.h"
#include "../../../vendor/ui/linux/third_party/fractional-scale-v1-protocol.c"
#undef WL_PRIVATE
#include "../../../vendor/ui/linux/third_party/cursor-shape-v1-client-protocol.h"
#include "../../../vendor/ui/linux/third_party/cursor-shape-v1-protocol.c"
#undef WL_PRIVATE
#include "../../../vendor/ui/linux/protocols/wlr-layer-shell-unstable-v1-client-protocol.h"
#include "../../../vendor/ui/linux/protocols/wlr-layer-shell-unstable-v1-protocol.c"
#undef WL_PRIVATE
#include "wayland/xdg-output-unstable-v1-client-protocol.h"
#include "wayland/xdg-output-unstable-v1-protocol.c"
/* Named in requests that aren't made here. */
WL_PRIVATE const struct wl_interface xdg_popup_interface = {.name = "xdg_popup", .version = 1};
WL_PRIVATE const struct wl_interface zwp_tablet_tool_v2_interface = {.name = "zwp_tablet_tool_v2", .version = 1};

typedef struct { int32_t x0, y0, x1, y1; } box;
typedef struct {
  struct wl_buffer *buffer;
  uint8_t *pixels;
  bool busy;    /* The compositor reads it. */
  box covered;  /* The part drawn on; the rest is clear. */
} page;
typedef struct screen {
  struct screen *next;
  layer *of;
  uint32_t name;
  struct wl_output *output;
  struct zxdg_output_v1 *place;
  struct wl_surface *surface;
  struct zwlr_layer_surface_v1 *role;
  struct wp_viewport *viewport;
  struct wp_fractional_scale_v1 *fraction;
  int32_t at_x, at_y;      /* Its logical place. */
  uint32_t logical_w, logical_h, scale; /* The work area, and 120ths of a pixel to a logical one. */
  int32_t w, h;            /* The pages' pixels. */
  page pages[2];
  size_t held;             /* Bytes of each page. */
  box shown;
} screen;
struct layer {
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct wl_seat *seat;
  struct wl_pointer *pointer;
  struct zwlr_layer_shell_v1 *shell;
  struct wp_viewporter *viewporter;
  struct wp_fractional_scale_manager_v1 *fractions;
  struct zxdg_output_manager_v1 *places;
  struct wp_cursor_shape_manager_v1 *shapes;
  struct wp_cursor_shape_device_v1 *shape;
  screen *screens;
  screen *under; /* The pointer's, from its entry to its leave, which a button held on her puts off. */
  double x, y;   /* Its logical place there. */
  bool down;
  uint8_t presses[64];
  int n;
};

static void press(layer *l, bool down) {
  if (l->down == down) return;
  l->down = down;
  if (l->n < 64) l->presses[l->n++] = down;
}
static uint32_t largest(const layer *l) {
  uint32_t most = 120;
  for (const screen *s = l->screens; s; s = s->next) if (s->scale > most) most = s->scale;
  return most;
}
static int32_t start(const layer *l, int32_t logical) { return (int32_t)((int64_t)logical * largest(l) / 120); }

/* The compositor's word on a page, and on a screen. */
static void on_release(void *own, struct wl_buffer *) { ((page *)own)->busy = false; }
static const struct wl_buffer_listener page_listener = {on_release};
static void drop_pages(screen *s) {
  for (int i = 0; i < 2; i++) {
    page *p = &s->pages[i];
    if (p->buffer) wl_buffer_destroy(p->buffer);
    if (p->pixels) munmap(p->pixels, s->held);
    *p = (page){0};
  }
  s->w = s->h = 0;
}
static void drop_screen(screen *s) {
  layer *l = s->of;
  if (l->under == s) l->under = nullptr, press(l, false);
  drop_pages(s);
  if (s->place) zxdg_output_v1_destroy(s->place);
  if (s->fraction) wp_fractional_scale_v1_destroy(s->fraction);
  if (s->viewport) wp_viewport_destroy(s->viewport);
  if (s->role) zwlr_layer_surface_v1_destroy(s->role);
  if (s->surface) wl_surface_destroy(s->surface);
  s->place = nullptr, s->fraction = nullptr, s->viewport = nullptr, s->role = nullptr, s->surface = nullptr;
  s->logical_w = s->logical_h = 0;
}
static void on_configure(void *own, struct zwlr_layer_surface_v1 *role, uint32_t serial, uint32_t w, uint32_t h) {
  screen *s = own;
  zwlr_layer_surface_v1_ack_configure(role, serial);
  if (w != s->logical_w || h != s->logical_h) drop_pages(s);
  s->logical_w = w, s->logical_h = h;
}
static void on_closed(void *own, struct zwlr_layer_surface_v1 *) { drop_screen(own); }
static const struct zwlr_layer_surface_v1_listener role_listener = {on_configure, on_closed};
static void on_scale(void *own, struct wp_fractional_scale_v1 *, uint32_t scale) {
  screen *s = own;
  if (scale != s->scale) drop_pages(s);
  s->scale = scale;
}
static const struct wp_fractional_scale_v1_listener fraction_listener = {on_scale};
/* An output's own place is 0, 0 in Hyprland, wherever it is. */
static void on_place(void *own, struct zxdg_output_v1 *, int32_t x, int32_t y) {
  screen *s = own;
  s->at_x = x, s->at_y = y;
}
static void on_size(void *, struct zxdg_output_v1 *, int32_t, int32_t) {}
static void on_placed(void *, struct zxdg_output_v1 *) {}
static const struct zxdg_output_v1_listener place_listener = {.logical_position = on_place, .logical_size = on_size, .done = on_placed};
static void on_geometry(void *, struct wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t, const char *, const char *, int32_t) {}
static void on_mode(void *, struct wl_output *, uint32_t, int32_t, int32_t, int32_t) {}
static void on_done(void *, struct wl_output *) {}
static void on_whole_scale(void *, struct wl_output *, int32_t) {}
/* Hyprland tells the second version's events whichever was asked for, and one without a listener ends the program. */
static const struct wl_output_listener output_listener = {.geometry = on_geometry, .mode = on_mode, .done = on_done, .scale = on_whole_scale};
static void cover(screen *s) {
  layer *l = s->of;
  s->place = zxdg_output_manager_v1_get_xdg_output(l->places, s->output);
  zxdg_output_v1_add_listener(s->place, &place_listener, s);
  s->surface = wl_compositor_create_surface(l->compositor);
  s->viewport = wp_viewporter_get_viewport(l->viewporter, s->surface);
  s->fraction = wp_fractional_scale_manager_v1_get_fractional_scale(l->fractions, s->surface);
  wp_fractional_scale_v1_add_listener(s->fraction, &fraction_listener, s);
  s->role = zwlr_layer_shell_v1_get_layer_surface(l->shell, s->surface, s->output, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "tsurugi-pet");
  zwlr_layer_surface_v1_add_listener(s->role, &role_listener, s);
  /* From edge to edge, but for what bars and docks keep. */
  zwlr_layer_surface_v1_set_anchor(s->role, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  struct wl_region *none = wl_compositor_create_region(l->compositor);
  wl_surface_set_input_region(s->surface, none);
  wl_region_destroy(none);
  wl_surface_commit(s->surface);
}

/* A press holds the pointer for the surface to its release, so that comes here from wherever it carried her. */
static void on_enter(void *own, struct wl_pointer *, uint32_t serial, struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y) {
  layer *l = own;
  l->under = nullptr;
  for (screen *s = l->screens; s; s = s->next) if (s->surface == surface) l->under = s;
  l->x = wl_fixed_to_double(x), l->y = wl_fixed_to_double(y);
  if (l->shape) wp_cursor_shape_device_v1_set_shape(l->shape, serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
}
static void on_leave(void *own, struct wl_pointer *, uint32_t, struct wl_surface *) {
  layer *l = own;
  l->under = nullptr;
  press(l, false);
}
static void on_motion(void *own, struct wl_pointer *, uint32_t, wl_fixed_t x, wl_fixed_t y) {
  layer *l = own;
  l->x = wl_fixed_to_double(x), l->y = wl_fixed_to_double(y);
}
static void on_button(void *own, struct wl_pointer *, uint32_t, uint32_t, uint32_t button, uint32_t state) {
  if (button == BTN_LEFT) press(own, state == WL_POINTER_BUTTON_STATE_PRESSED);
}
static void on_axis(void *, struct wl_pointer *, uint32_t, uint32_t, wl_fixed_t) {}
static const struct wl_pointer_listener pointer_listener = {.enter = on_enter, .leave = on_leave, .motion = on_motion, .button = on_button, .axis = on_axis};
static void on_seat(void *own, struct wl_seat *seat, uint32_t has) {
  layer *l = own;
  bool points = has & WL_SEAT_CAPABILITY_POINTER;
  if (points && !l->pointer) {
    l->pointer = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(l->pointer, &pointer_listener, l);
    if (l->shapes) l->shape = wp_cursor_shape_manager_v1_get_pointer(l->shapes, l->pointer);
  } else if (!points && l->pointer) {
    if (l->shape) wp_cursor_shape_device_v1_destroy(l->shape);
    wl_pointer_destroy(l->pointer);
    l->shape = nullptr, l->pointer = nullptr, l->under = nullptr;
    press(l, false);
  }
}
static const struct wl_seat_listener seat_listener = {.capabilities = on_seat};

static bool complete(const layer *l) { return l->compositor && l->shm && l->shell && l->viewporter && l->fractions && l->places; }
static void on_global(void *own, struct wl_registry *r, uint32_t name, const char *kind, uint32_t version) {
  layer *l = own;
#define BIND(field, interface) else if (!strcmp(kind, interface.name) && !l->field) l->field = wl_registry_bind(r, name, &interface, 1)
  if (!strcmp(kind, wl_output_interface.name)) {
    screen *s = calloc(1, sizeof *s), **end = &l->screens;
    if (!s) abort();
    *s = (screen){.of = l, .name = name, .scale = 120, .output = wl_registry_bind(r, name, &wl_output_interface, version < 2 ? version : 2)};
    wl_output_add_listener(s->output, &output_listener, s);
    while (*end) end = &(*end)->next;
    *end = s;
  }
  BIND(compositor, wl_compositor_interface);
  BIND(shm, wl_shm_interface);
  BIND(seat, wl_seat_interface);
  BIND(shell, zwlr_layer_shell_v1_interface);
  BIND(viewporter, wp_viewporter_interface);
  BIND(fractions, wp_fractional_scale_manager_v1_interface);
  BIND(places, zxdg_output_manager_v1_interface);
  BIND(shapes, wp_cursor_shape_manager_v1_interface);
#undef BIND
}
static void on_gone(void *own, struct wl_registry *, uint32_t name) {
  for (screen **at = &((layer *)own)->screens; *at; at = &(*at)->next) {
    if ((*at)->name != name) continue;
    screen *s = *at;
    drop_screen(s);
    *at = s->next;
    wl_output_destroy(s->output);
    free(s);
    return;
  }
}
static const struct wl_registry_listener registry_listener = {on_global, on_gone};

void layer_close(layer *l) {
  while (l->screens) on_gone(l, nullptr, l->screens->name);
  /* The rest goes with the connection. */
  wl_display_disconnect(l->display);
  free(l);
}
layer *layer_open(void) {
  if (!getenv("WAYLAND_DISPLAY")) return nullptr;
  struct wl_display *display = wl_display_connect(nullptr);
  if (!display) return nullptr;
  layer *l = calloc(1, sizeof *l);
  if (!l) abort();
  l->display = display, l->registry = wl_display_get_registry(display);
  wl_registry_add_listener(l->registry, &registry_listener, l);
  if (wl_display_roundtrip(display) < 0 || !complete(l)) return layer_close(l), nullptr;
  if (l->seat) wl_seat_add_listener(l->seat, &seat_listener, l);
  for (screen *s = l->screens; s; s = s->next) cover(s);
  /* The first tells how large the screens are, the second their scales, which some tell only once a surface is theirs. */
  if (wl_display_roundtrip(display) < 0 || wl_display_roundtrip(display) < 0) return layer_close(l), nullptr;
  return l;
}

int64_t layer_input(layer *l) {
  kh_result *r = kh_result_new();
  while (wl_display_prepare_read(l->display) != 0) wl_display_dispatch_pending(l->display);
  wl_display_flush(l->display);
  struct pollfd ready = {.fd = wl_display_get_fd(l->display), .events = POLLIN};
  if (poll(&ready, 1, 0) > 0) wl_display_read_events(l->display);
  else wl_display_cancel_read(l->display);
  if (wl_display_dispatch_pending(l->display) < 0) return kh_fail(r, -1, "the Wayland compositor is gone");
  /* A screen that came since. */
  for (screen *s = l->screens; s; s = s->next) if (!s->surface) cover(s);
  double x = 0, y = 0;
  if (l->under) {
    /* The pointer may be over another screen by now, whose scale is another. */
    x = l->under->at_x + l->x, y = l->under->at_y + l->y;
    screen *on = l->under;
    for (screen *s = l->screens; s; s = s->next) if (s->logical_w && x >= s->at_x && y >= s->at_y && x < s->at_x + (double)s->logical_w && y < s->at_y + (double)s->logical_h) on = s;
    x = start(l, on->at_x) + (x - on->at_x) * on->scale / 120, y = start(l, on->at_y) + (y - on->at_y) * on->scale / 120;
  }
  kh_put_u8(r, l->under != nullptr);
  kh_put_f32(r, (float)x), kh_put_f32(r, (float)y);
  kh_put(r, l->presses, (size_t)l->n);
  l->n = 0;
  return kh_done(r);
}
int64_t layer_screens(layer *l) {
  kh_result *r = kh_result_new();
  for (screen *s = l->screens; s; s = s->next) {
    if (!s->logical_w || !s->logical_h) continue;
    kh_put_f32(r, (float)start(l, s->at_x)), kh_put_f32(r, (float)start(l, s->at_y));
    kh_put_f32(r, (float)(s->logical_w * s->scale / 120)), kh_put_f32(r, (float)(s->logical_h * s->scale / 120)), kh_put_f32(r, (float)s->scale / 120);
  }
  return kh_done(r);
}

static bool open_pages(screen *s) {
  s->w = (int32_t)((s->logical_w * s->scale + 60) / 120), s->h = (int32_t)((s->logical_h * s->scale + 60) / 120);
  s->held = (size_t)s->w * s->h * 4;
  for (int i = 0; i < 2; i++) {
    page *p = &s->pages[i];
    int fd = memfd_create("tsurugi-pet", MFD_CLOEXEC);
    if (fd < 0) return false;
    void *pixels = ftruncate(fd, (off_t)s->held) ? MAP_FAILED : mmap(nullptr, s->held, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pixels == MAP_FAILED) return close(fd), false;
    p->pixels = pixels;
    struct wl_shm_pool *pool = wl_shm_create_pool(s->of->shm, fd, (int32_t)s->held);
    p->buffer = wl_shm_pool_create_buffer(pool, 0, s->w, s->h, s->w * 4, WL_SHM_FORMAT_ARGB8888);
    wl_buffer_add_listener(p->buffer, &page_listener, p);
    wl_shm_pool_destroy(pool);
    close(fd);
  }
  return true;
}
static box within(box a, const screen *s) {
  a.x0 = a.x0 > 0 ? a.x0 : 0, a.y0 = a.y0 > 0 ? a.y0 : 0, a.x1 = a.x1 < s->w ? a.x1 : s->w, a.y1 = a.y1 < s->h ? a.y1 : s->h;
  return a.x0 < a.x1 && a.y0 < a.y1 ? a : (box){0};
}
/* What the picture draws on, by the runs of each logical row's middle. */
static struct wl_region *shape(const screen *s, const page *p) {
  struct wl_region *own = wl_compositor_create_region(s->of->compositor);
  box c = p->covered;
  double scale = s->scale / 120.0;
  for (int32_t row = (int32_t)(c.y0 / scale); row * scale < c.y1; row++) {
    int32_t y = (int32_t)((row + 0.5) * scale);
    if (y < c.y0 || y >= c.y1) continue;
    const uint8_t *line = p->pixels + (size_t)y * s->w * 4;
    for (int32_t x = c.x0; x < c.x1;) {
      int32_t from = x;
      bool on = line[x * 4 + 3] > 0;
      while (x < c.x1 && (line[x * 4 + 3] > 0) == on) x++;
      int32_t left = (int32_t)lround(from / scale), right = (int32_t)lround(x / scale);
      if (on && right > left) wl_region_add(own, left, row, right - left, 1);
    }
  }
  return own;
}
/* Has the screen show the picture's `pixels` at `at`, or nothing. */
static void put(screen *s, box at, const uint8_t *pixels) {
  box last = s->shown;
  if (!s->w) {
    if (!open_pages(s)) return drop_pages(s);
    last = (box){0, 0, s->w, s->h};
  }
  page *p = !s->pages[0].busy ? &s->pages[0] : !s->pages[1].busy ? &s->pages[1] : nullptr;
  if (!p) return; /* The next picture comes soon. */
  for (int32_t y = p->covered.y0; y < p->covered.y1; y++) memset(p->pixels + ((size_t)y * s->w + p->covered.x0) * 4, 0, (size_t)(p->covered.x1 - p->covered.x0) * 4);
  box own = p->covered = pixels ? within(at, s) : (box){0};
  for (int32_t y = own.y0; y < own.y1; y++) memcpy(p->pixels + ((size_t)y * s->w + own.x0) * 4, pixels + ((size_t)(y - at.y0) * (at.x1 - at.x0) + (own.x0 - at.x0)) * 4, (size_t)(own.x1 - own.x0) * 4);
  wl_surface_attach(s->surface, p->buffer, 0, 0);
  /* The version bound here takes damage in logical pixels. */
  for (int i = 0; i < 2; i++) {
    box d = i ? own : last;
    int32_t x0 = (int32_t)((int64_t)d.x0 * 120 / s->scale), y0 = (int32_t)((int64_t)d.y0 * 120 / s->scale);
    if (d.x1) wl_surface_damage(s->surface, x0, y0, (int32_t)((int64_t)d.x1 * 120 / s->scale) + 1 - x0, (int32_t)((int64_t)d.y1 * 120 / s->scale) + 1 - y0);
  }
  wp_viewport_set_destination(s->viewport, (int32_t)s->logical_w, (int32_t)s->logical_h);
  struct wl_region *hits = shape(s, p);
  wl_surface_set_input_region(s->surface, hits);
  wl_region_destroy(hits);
  wl_surface_commit(s->surface);
  p->busy = true, s->shown = own;
}
void layer_show(layer *l, int32_t x, int32_t y, int32_t cx, int32_t cy, uint32_t cw, uint32_t ch, const uint8_t *pixels) {
  box at = {x + cx, y + cy, x + cx + (int32_t)cw, y + cy + (int32_t)ch};
  for (screen *s = l->screens; s; s = s->next) {
    if (!s->logical_w || !s->logical_h || !s->surface) continue;
    int32_t left = start(l, s->at_x), top = start(l, s->at_y);
    box own = {at.x0 - left, at.y0 - top, at.x1 - left, at.y1 - top};
    bool on = own.x0 < (int32_t)(s->logical_w * s->scale / 120) && own.y0 < (int32_t)(s->logical_h * s->scale / 120) && own.x1 > 0 && own.y1 > 0;
    if (on || s->shown.x1) put(s, own, on ? pixels : nullptr);
  }
  wl_display_flush(l->display);
}
