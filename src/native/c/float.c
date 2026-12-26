/* A pet's window on X11, and under Wayland where `layer.c` finds no layers: one with an alpha channel that the compositor blends, and
   an input shape cut to the picture, so a click hits what shows and nothing else.

   The window is a dock, which window managers keep over other windows but under a full-screen one, on every workspace, and out of
   the taskbar, never focus, and leave where it puts itself. */
#include "layer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/randr.h>
#include <xcb/shape.h>
#include <xcb/xcb.h>

enum { DEPTH = 32, LEFT = 1 };
typedef struct {
  layer *layer; /* What she's on instead of a window, and then nothing else here is. */
  xcb_connection_t *x;
  xcb_window_t root, window;
  xcb_gcontext_t context; /* Fills with clear pixels. */
  xcb_atom_t area, desktop;
  xcb_shape_kind_t cuts; /* Where a click hits, or all that shows where no compositor blends the rest away. */
  bool shown;
  int16_t at_x, at_y;
  xcb_pixmap_t canvas; /* What the window is copied from, so it never shows half a picture. */
  uint16_t w, h;
  xcb_rectangle_t covered; /* The part the last picture covers; the rest is clear. */
} floating;

static xcb_atom_t atom(xcb_connection_t *x, const char *name) {
  xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(x, xcb_intern_atom(x, false, (uint16_t)strlen(name), name), nullptr);
  xcb_atom_t own = r ? r->atom : XCB_ATOM_NONE;
  free(r);
  return own;
}
void kh_float_close(int64_t handle) {
  floating *f = (floating *)(intptr_t)handle;
  /* The server destroys what the connection made. */
  if (f->layer) layer_close(f->layer);
  else xcb_disconnect(f->x);
  free(f);
}
static int64_t failed(kh_result *r, floating *f, const char *why) {
  kh_float_close((int64_t)(intptr_t)f);
  return kh_fail(r, -1, why);
}
/* A window that stays hidden until the first picture. */
int64_t kh_float_open(void) {
  kh_result *r = kh_result_new();
  floating *f = calloc(1, sizeof *f);
  if (!f) abort();
  if ((f->layer = layer_open())) {
    kh_put_i64(r, (int64_t)(intptr_t)f);
    return kh_done(r);
  }
  int number = 0;
  f->x = xcb_connect(nullptr, &number);
  if (xcb_connection_has_error(f->x)) return failed(r, f, "no X server answers");
  xcb_screen_iterator_t screens = xcb_setup_roots_iterator(xcb_get_setup(f->x));
  for (int i = 0; i < number && screens.rem > 1; i++) xcb_screen_next(&screens);
  xcb_screen_t *screen = screens.data;
  f->root = screen->root;
  xcb_visualid_t visual = 0;
  for (xcb_depth_iterator_t d = xcb_screen_allowed_depths_iterator(screen); d.rem && !visual; xcb_depth_next(&d)) {
    if (d.data->depth != DEPTH) continue;
    for (xcb_visualtype_iterator_t v = xcb_depth_visuals_iterator(d.data); v.rem && !visual; xcb_visualtype_next(&v)) if (v.data->_class == XCB_VISUAL_CLASS_TRUE_COLOR) visual = v.data->visual_id;
  }
  if (!visual) return failed(r, f, "the X server has no windows with an alpha channel");
  char name[32];
  snprintf(name, sizeof name, "_NET_WM_CM_S%d", number);
  xcb_get_selection_owner_reply_t *owner = xcb_get_selection_owner_reply(f->x, xcb_get_selection_owner(f->x, atom(f->x, name)), nullptr);
  f->cuts = owner && owner->owner ? XCB_SHAPE_SK_INPUT : XCB_SHAPE_SK_BOUNDING;
  free(owner);
  f->area = atom(f->x, "_NET_WORKAREA"), f->desktop = atom(f->x, "_NET_CURRENT_DESKTOP");

  xcb_colormap_t colors = xcb_generate_id(f->x);
  xcb_create_colormap(f->x, XCB_COLORMAP_ALLOC_NONE, colors, f->root, visual);
  f->window = xcb_generate_id(f->x);
  /* Without a gravity, a new size blanks it until the next picture. */
  const uint32_t own[] = {0, 0, XCB_GRAVITY_NORTH_WEST, XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE, colors};
  xcb_void_cookie_t made = xcb_create_window_checked(f->x, DEPTH, f->window, f->root, 0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, visual, XCB_CW_BACK_PIXEL | XCB_CW_BORDER_PIXEL | XCB_CW_BIT_GRAVITY | XCB_CW_EVENT_MASK | XCB_CW_COLORMAP, own);
  xcb_generic_error_t *e = xcb_request_check(f->x, made);
  if (e) return free(e), failed(r, f, "the X server made no window");
  xcb_change_property(f->x, XCB_PROP_MODE_REPLACE, f->window, atom(f->x, "_NET_WM_NAME"), atom(f->x, "UTF8_STRING"), 8, 11, "Tsurugi pet");
  xcb_atom_t dock = atom(f->x, "_NET_WM_WINDOW_TYPE_DOCK");
  xcb_change_property(f->x, XCB_PROP_MODE_REPLACE, f->window, atom(f->x, "_NET_WM_WINDOW_TYPE"), XCB_ATOM_ATOM, 32, 1, &dock);
  const uint32_t every = UINT32_MAX, hints[9] = {1 /* whether it takes the keyboard: no */}, place[18] = {1 /* where it puts itself */};
  xcb_change_property(f->x, XCB_PROP_MODE_REPLACE, f->window, atom(f->x, "_NET_WM_DESKTOP"), XCB_ATOM_CARDINAL, 32, 1, &every);
  xcb_change_property(f->x, XCB_PROP_MODE_REPLACE, f->window, XCB_ATOM_WM_HINTS, XCB_ATOM_WM_HINTS, 32, 9, hints);
  xcb_change_property(f->x, XCB_PROP_MODE_REPLACE, f->window, XCB_ATOM_WM_NORMAL_HINTS, XCB_ATOM_WM_SIZE_HINTS, 32, 18, place);
  f->context = xcb_generate_id(f->x);
  xcb_create_gc(f->x, f->context, f->window, XCB_GC_FOREGROUND, &(uint32_t){0});
  xcb_flush(f->x);
  kh_put_i64(r, (int64_t)(intptr_t)f);
  return kh_done(r);
}

/* Whether the pointer's place is known, and it, then a byte for each time its left button went down on her, or up after that. X
   holds the pointer for the window from a press to its release, so that comes here from wherever it carried her. */
int64_t kh_float_input(int64_t handle) {
  floating *f = (floating *)(intptr_t)handle;
  if (f->layer) return layer_input(f->layer);
  kh_result *r = kh_result_new();
  xcb_query_pointer_reply_t *at = xcb_query_pointer_reply(f->x, xcb_query_pointer(f->x, f->root), nullptr);
  kh_put_u8(r, at != nullptr);
  kh_put_f32(r, at ? at->root_x : 0), kh_put_f32(r, at ? at->root_y : 0);
  free(at);
  for (xcb_generic_event_t *e; (e = xcb_poll_for_event(f->x)); free(e)) {
    int kind = e->response_type & 127;
    if ((kind == XCB_BUTTON_PRESS || kind == XCB_BUTTON_RELEASE) && ((xcb_button_press_event_t *)e)->detail == LEFT) kh_put_u8(r, kind == XCB_BUTTON_PRESS);
  }
  if (xcb_connection_has_error(f->x)) return kh_fail(r, -1, "the X server is gone");
  return kh_done(r);
}

static xcb_get_property_reply_t *property(floating *f, xcb_atom_t name, xcb_atom_t kind, uint32_t words) {
  return xcb_get_property_reply(f->x, xcb_get_property(f->x, false, f->root, name, kind, 0, words), nullptr);
}
/* The screens, the main one first: each one's work area as x, y, width and height, and its pixels to a logical one. */
int64_t kh_float_screens(int64_t handle) {
  floating *f = (floating *)(intptr_t)handle;
  if (f->layer) return layer_screens(f->layer);
  kh_result *r = kh_result_new();
  float scale = 1;
  xcb_get_property_reply_t *text = property(f, XCB_ATOM_RESOURCE_MANAGER, XCB_ATOM_STRING, 65536);
  if (text) {
    int n = xcb_get_property_value_length(text);
    char *own = strndup(xcb_get_property_value(text), n), *dpi = own ? strstr(own, "Xft.dpi:") : nullptr;
    if (dpi && atof(dpi + 8) > 0) scale = (float)atof(dpi + 8) / 96;
    free(own);
  }
  free(text);
  int32_t work[4] = {0};
  xcb_get_property_reply_t *now = property(f, f->desktop, XCB_ATOM_CARDINAL, 1), *all = property(f, f->area, XCB_ATOM_CARDINAL, 4096);
  if (all) {
    uint32_t desktop = now && xcb_get_property_value_length(now) >= 4 ? *(uint32_t *)xcb_get_property_value(now) : 0;
    uint32_t held = (uint32_t)xcb_get_property_value_length(all) / 16;
    if (held) memcpy(work, (int32_t *)xcb_get_property_value(all) + 4 * (desktop < held ? desktop : 0), sizeof work);
  }
  free(now), free(all);
  xcb_randr_get_monitors_reply_t *monitors = xcb_randr_get_monitors_reply(f->x, xcb_randr_get_monitors(f->x, f->root, true), nullptr);
  /* The work area is one for all screens: one screen's when it's within it, and else what every screen has of it. */
  bool within = false;
  for (int pass = 0; monitors && pass < 3; pass++) {
    for (xcb_randr_monitor_info_iterator_t m = xcb_randr_get_monitors_monitors_iterator(monitors); m.rem; xcb_randr_monitor_info_next(&m)) {
      int32_t x0 = m.data->x, y0 = m.data->y, x1 = x0 + m.data->width, y1 = y0 + m.data->height;
      int32_t ax = work[0], ay = work[1], bx = ax + work[2], by = ay + work[3];
      bool holds = work[2] > 0 && ax >= x0 && ay >= y0 && bx <= x1 && by <= y1;
      if (pass == 0) { within |= holds; continue; }
      if ((pass == 1) != (m.data->primary != 0)) continue;
      if (work[2] > 0 && work[3] > 0 && (holds || !within)) {
        int32_t cx0 = x0 > ax ? x0 : ax, cy0 = y0 > ay ? y0 : ay, cx1 = x1 < bx ? x1 : bx, cy1 = y1 < by ? y1 : by;
        if (cx1 > cx0 && cy1 > cy0) x0 = cx0, y0 = cy0, x1 = cx1, y1 = cy1;
      }
      kh_put_f32(r, x0), kh_put_f32(r, y0), kh_put_f32(r, x1 - x0), kh_put_f32(r, y1 - y0), kh_put_f32(r, scale);
    }
  }
  free(monitors);
  return kh_done(r);
}

/* What the picture draws on, by the runs of each of its rows. */
static size_t shape(const uint8_t *pixels, uint16_t w, uint16_t h, xcb_rectangle_t **out) {
  size_t n = 0, room = 0;
  xcb_rectangle_t *runs = nullptr;
  for (uint32_t y = 0; y < h; y++) {
    const uint8_t *row = pixels + (size_t)y * w * 4;
    for (uint32_t x = 0; x < w;) {
      uint32_t from = x;
      bool on = row[x * 4 + 3] > 0;
      while (x < w && (row[x * 4 + 3] > 0) == on) x++;
      if (!on) continue;
      if (n == room && !(runs = realloc(runs, (room = room ? room * 2 : 1024) * sizeof *runs))) abort();
      runs[n++] = (xcb_rectangle_t){(int16_t)from, (int16_t)y, (uint16_t)(x - from), 1};
    }
  }
  *out = runs;
  return n;
}
/* Shows a picture `w`×`h` large at `x` and `y`, of which the part at `cx` and `cy` has the `pixels`, premultiplied BGRA, and the rest
   is clear. */
void kh_float_show(int64_t handle, int32_t x, int32_t y, uint32_t w, uint32_t h, int32_t cx, int32_t cy, uint32_t cw, uint32_t ch, const uint8_t *pixels, size_t n) {
  floating *f = (floating *)(intptr_t)handle;
  if (n < (size_t)cw * ch * 4) return;
  if (f->layer) return layer_show(f->layer, x, y, cx, cy, cw, ch, pixels);
  bool sized = !f->canvas || f->w != w || f->h != h;
  if (sized) {
    if (f->canvas) xcb_free_pixmap(f->x, f->canvas);
    f->canvas = xcb_generate_id(f->x);
    f->w = (uint16_t)w, f->h = (uint16_t)h;
    xcb_create_pixmap(f->x, DEPTH, f->canvas, f->window, f->w, f->h);
    /* X leaves it unset. */
    f->covered = (xcb_rectangle_t){0, 0, f->w, f->h};
  }
  xcb_poly_fill_rectangle(f->x, f->canvas, f->context, 1, &f->covered);
  f->covered = (xcb_rectangle_t){(int16_t)cx, (int16_t)cy, (uint16_t)cw, (uint16_t)ch};
  /* As many rows as a request holds at a time, whose header is small. */
  size_t row = (size_t)cw * 4, rows = ((size_t)xcb_get_maximum_request_length(f->x) * 4 - 64) / row;
  for (size_t from = 0; from < ch; from += rows) {
    size_t own = ch - from < rows ? ch - from : rows;
    xcb_put_image(f->x, XCB_IMAGE_FORMAT_Z_PIXMAP, f->canvas, f->context, (uint16_t)cw, (uint16_t)own, (int16_t)cx, (int16_t)(cy + (int32_t)from), 0, DEPTH, (uint32_t)(own * row), pixels + from * row);
  }
  if (sized || !f->shown || f->at_x != x || f->at_y != y) xcb_configure_window(f->x, f->window, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, (uint32_t[]){(uint32_t)x, (uint32_t)y, w, h});
  f->at_x = (int16_t)x, f->at_y = (int16_t)y;
  xcb_rectangle_t *runs;
  size_t count = shape(pixels, (uint16_t)cw, (uint16_t)ch, &runs);
  xcb_shape_rectangles(f->x, XCB_SHAPE_SO_SET, f->cuts, XCB_CLIP_ORDERING_YX_BANDED, f->window, (int16_t)cx, (int16_t)cy, (uint32_t)count, runs);
  free(runs);
  if (!f->shown) xcb_map_window(f->x, f->window);
  f->shown = true;
  /* All of it, as X forgets what a window holds while it's hidden. */
  xcb_copy_area(f->x, f->canvas, f->window, f->context, 0, 0, 0, 0, f->w, f->h);
  xcb_flush(f->x);
}
