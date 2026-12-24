/* The page files Blood's own decoders can't read: AVIF by libavif and dav1d, JPEG XL by libjxl, colour profiles by Little CMS,
   PDF by PDFium, and PNG written by libpng. */
#include "result.h"
#include <avif/avif.h>
#include <jxl/decode.h>
#include <lcms2.h>
#include <math.h>
#include <fpdf_edit.h>
#include <fpdf_transformpage.h>
#include <fpdfview.h>
#include <png.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <zlib.h>

static const uint64_t MOST = 1ull << 28;
static bool is_avif(const uint8_t *s, size_t n) { return n >= 12 && !memcmp(s + 4, "ftypavif", 8); }
static bool is_jxl(const uint8_t *s, size_t n) {
  JxlSignature sign = JxlSignatureCheck(s, n);
  return sign == JXL_SIG_CODESTREAM || sign == JXL_SIG_CONTAINER;
}

/* The size of an AVIF or a JPEG XL; nothing for another file. */
int64_t kh_image_size(const uint8_t *s, size_t n) {
  kh_result *r = kh_result_new();
  if (is_avif(s, n)) {
    avifDecoder *d = avifDecoderCreate();
    if (d && avifDecoderSetIOMemory(d, s, n) == AVIF_RESULT_OK && avifDecoderParse(d) == AVIF_RESULT_OK) {
      kh_put_u32(r, d->image->width);
      kh_put_u32(r, d->image->height);
    }
    if (d) avifDecoderDestroy(d);
  } else if (is_jxl(s, n)) {
    JxlDecoder *d = JxlDecoderCreate(NULL);
    JxlBasicInfo info;
    JxlDecoderSubscribeEvents(d, JXL_DEC_BASIC_INFO);
    JxlDecoderSetInput(d, s, n);
    if (JxlDecoderProcessInput(d) == JXL_DEC_BASIC_INFO && JxlDecoderGetBasicInfo(d, &info) == JXL_DEC_SUCCESS) {
      kh_put_u32(r, info.xsize);
      kh_put_u32(r, info.ysize);
    }
    JxlDecoderDestroy(d);
  }
  return kh_done(r);
}

/* The first image of an AVIF or a JPEG XL as RGBA in 8 bits, in its own colours. */
int64_t kh_image_decode(const uint8_t *s, size_t n) {
  kh_result *r = kh_result_new();
  if (is_avif(s, n)) {
    avifDecoder *d = avifDecoderCreate();
    avifRGBImage rgb = {0};
    if (!d) return kh_fail(r, 1, "no memory");
    avifResult e = avifDecoderSetIOMemory(d, s, n);
    if (e == AVIF_RESULT_OK) e = avifDecoderParse(d);
    if (e == AVIF_RESULT_OK) e = avifDecoderNextImage(d);
    if (e == AVIF_RESULT_OK) {
      avifRGBImageSetDefaults(&rgb, d->image);
      rgb.depth = 8;
      rgb.chromaUpsampling = AVIF_CHROMA_UPSAMPLING_NEAREST;
      rgb.format = AVIF_RGB_FORMAT_RGBA;
      e = (uint64_t)rgb.width * rgb.height > MOST ? AVIF_RESULT_INVALID_ARGUMENT : avifRGBImageAllocatePixels(&rgb);
    }
    if (e == AVIF_RESULT_OK) e = avifImageYUVToRGB(d->image, &rgb);
    if (e == AVIF_RESULT_OK) for (uint32_t y = 0; y < rgb.height; y++) kh_put(r, rgb.pixels + (size_t)y * rgb.rowBytes, (size_t)rgb.width * 4);
    avifRGBImageFreePixels(&rgb);
    avifDecoderDestroy(d);
    return e == AVIF_RESULT_OK ? kh_done(r) : kh_fail(r, 1, avifResultToString(e));
  }
  JxlDecoder *d = JxlDecoderCreate(NULL);
  const JxlPixelFormat how = {4, JXL_TYPE_UINT8, JXL_LITTLE_ENDIAN, 0};
  uint8_t *pixels = NULL;
  size_t size = 0;
  JxlDecoderSubscribeEvents(d, JXL_DEC_FULL_IMAGE);
  JxlDecoderSetInput(d, s, n);
  JxlDecoderCloseInput(d);
  JxlDecoderStatus state;
  while ((state = JxlDecoderProcessInput(d)) == JXL_DEC_NEED_IMAGE_OUT_BUFFER && !pixels) {
    if (JxlDecoderImageOutBufferSize(d, &how, &size) != JXL_DEC_SUCCESS || size > MOST * 4 || !(pixels = malloc(size)) ||
        JxlDecoderSetImageOutBuffer(d, &how, pixels, size) != JXL_DEC_SUCCESS) break;
  }
  if (state == JXL_DEC_FULL_IMAGE) kh_put(r, pixels, size);
  free(pixels);
  JxlDecoderDestroy(d);
  return state == JXL_DEC_FULL_IMAGE ? kh_done(r) : kh_fail(r, 1, "the JPEG XL can't be read");
}

static uint32_t big(const uint8_t *s) { return (uint32_t)s[0] << 24 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 8 | s[3]; }
static uint32_t little(const uint8_t *s) { return (uint32_t)s[3] << 24 | (uint32_t)s[2] << 16 | (uint32_t)s[1] << 8 | s[0]; }

/* The colour profile a file embeds, to be freed, and whether its pixels are grey. An AVIF's isn't read, as the reference's
   decoder doesn't give it. */
static uint8_t *profile_of(const uint8_t *s, size_t n, size_t *len, bool *grey) {
  uint8_t *out = NULL;
  *len = 0;
  *grey = false;
  if (n > 4 && s[0] == 0xff && s[1] == 0xd8) {
    for (size_t at = 2; at + 4 <= n && s[at] == 0xff;) {
      uint8_t mark = s[at + 1];
      if (mark == 0xff) { at++; continue; }
      if (mark == 0xda || mark == 0xd9) break;
      size_t held = (size_t)s[at + 2] << 8 | s[at + 3];
      if (held < 2 || at + 2 + held > n) break;
      if (mark >= 0xc0 && mark <= 0xcf && mark != 0xc4 && mark != 0xc8 && mark != 0xcc && held >= 8) *grey = s[at + 9] == 1;
      /* Its parts are in order in every file seen. */
      if (mark == 0xe2 && held > 16 && !memcmp(s + at + 4, "ICC_PROFILE", 12)) {
        uint8_t *more = realloc(out, *len + held - 16);
        if (!more) abort();
        out = more;
        memcpy(out + *len, s + at + 18, held - 16);
        *len += held - 16;
      }
      at += 2 + held;
    }
  } else if (n > 33 && !memcmp(s, "\x89PNG\r\n\x1a\n", 8)) {
    *grey = s[25] == 0 || s[25] == 4;
    for (size_t at = 8; at + 12 <= n;) {
      size_t held = big(s + at);
      if (held > n - at - 12 || !memcmp(s + at + 4, "IDAT", 4)) break;
      if (!memcmp(s + at + 4, "iCCP", 4)) {
        const uint8_t *own = s + at + 8, *end = memchr(own, 0, held);
        if (end && (size_t)(end - own) + 2 < held) {
          uLongf room = 1 << 24;
          if (!(out = malloc(room))) abort();
          if (uncompress(out, &room, end + 2, held - (size_t)(end - own) - 2) != Z_OK) { free(out); out = NULL; room = 0; }
          *len = room;
        }
        break;
      }
      at += 12 + held;
    }
  } else if (n > 30 && !memcmp(s, "RIFF", 4) && !memcmp(s + 8, "WEBP", 4)) {
    for (size_t at = 12; at + 8 <= n;) {
      size_t held = little(s + at + 4);
      if (held > n - at - 8) break;
      if (!memcmp(s + at, "ICCP", 4)) {
        if (!(out = malloc(held + 1))) abort();
        memcpy(out, s + at + 8, *len = held);
        break;
      }
      at += 8 + held + (held & 1);
    }
  } else if (is_jxl(s, n)) {
    JxlDecoder *d = JxlDecoderCreate(NULL);
    JxlBasicInfo info;
    JxlDecoderSubscribeEvents(d, JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING);
    JxlDecoderSetInput(d, s, n);
    JxlDecoderCloseInput(d);
    if (JxlDecoderProcessInput(d) == JXL_DEC_BASIC_INFO && JxlDecoderGetBasicInfo(d, &info) == JXL_DEC_SUCCESS) *grey = info.num_color_channels == 1;
    if (JxlDecoderProcessInput(d) == JXL_DEC_COLOR_ENCODING && JxlDecoderGetICCProfileSize(d, JXL_COLOR_PROFILE_TARGET_DATA, len) == JXL_DEC_SUCCESS && *len) {
      if (!(out = malloc(*len))) abort();
      if (JxlDecoderGetColorAsICCProfile(d, JXL_COLOR_PROFILE_TARGET_DATA, out, *len) != JXL_DEC_SUCCESS) *len = 0;
    }
    JxlDecoderDestroy(d);
  }
  return out;
}

/* Whether a file's pixels are converted from the profile it embeds: one that parses, of the channels they have. */
static cmsHPROFILE usable(const uint8_t *s, size_t n, bool *grey) {
  size_t len;
  uint8_t *icc = profile_of(s, n, &len, grey);
  cmsHPROFILE p = len ? cmsOpenProfileFromMem(icc, (cmsUInt32Number)len) : NULL;
  free(icc);
  if (p && cmsGetColorSpace(p) != (*grey ? cmsSigGrayData : cmsSigRgbData)) { cmsCloseProfile(p); p = NULL; }
  return p;
}
uint8_t kh_image_profiled(const uint8_t *s, size_t n) {
  bool grey;
  cmsHPROFILE p = usable(s, n, &grey);
  if (p) cmsCloseProfile(p);
  return p != NULL;
}

/* RGBA pixels as a PNG of the channels they need, to be freed; NULL when it can't be written. */
static uint8_t *png(uint32_t w, uint32_t h, const uint8_t *rgba, size_t *len) {
  bool clear = false, grey = true;
  for (size_t i = 0, n = (size_t)w * h; i < n; i++) {
    const uint8_t *p = rgba + 4 * i;
    clear |= p[3] != 255;
    grey &= p[0] == p[1] && p[1] == p[2];
  }
  size_t each = (grey ? 1 : 3) + clear, n = (size_t)w * h;
  uint8_t *own = malloc(n * each + 1);
  if (!own) abort();
  for (size_t i = 0; i < n; i++) {
    const uint8_t *p = rgba + 4 * i;
    uint8_t *q = own + each * i;
    *q++ = p[0];
    if (!grey) { *q++ = p[1]; *q++ = p[2]; }
    if (clear) *q = p[3];
  }
  png_image image = {.version = PNG_IMAGE_VERSION, .width = w, .height = h, .format = (grey ? 0 : PNG_FORMAT_FLAG_COLOR) | (clear ? PNG_FORMAT_FLAG_ALPHA : 0), .flags = PNG_IMAGE_FLAG_FAST};
  png_alloc_size_t room = PNG_IMAGE_PNG_SIZE_MAX(image);
  uint8_t *out = malloc(room);
  if (!out) abort();
  bool done = png_image_write_to_memory(&image, out, &room, 0, own, 0, NULL);
  free(own);
  if (!done) { free(out); return NULL; }
  *len = room;
  return out;
}

/* The file `s`, whose RGBA `pixels` are, in sRGB as a PNG; nothing when that moves no channel more than a level, which no one
   sees, so a page tagged sRGB keeps its bytes. */
int64_t kh_image_srgb(const uint8_t *s, size_t n, uint32_t w, uint32_t h, const uint8_t *pixels, size_t held) {
  kh_result *r = kh_result_new();
  bool grey;
  cmsHPROFILE from = usable(s, n, &grey), to = NULL;
  if (!from || held != (size_t)w * h * 4) return kh_done(r);
  if (grey) {
    cmsToneCurve *curve = cmsBuildParametricToneCurve(NULL, 4, (cmsFloat64Number[5]){2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045});
    to = cmsCreateGrayProfile(cmsD50_xyY(), curve);
    cmsFreeToneCurve(curve);
  } else to = cmsCreate_sRGBProfile();
  /* Joined into one table, a grey's curves are ten off in its darkest levels. */
  cmsHTRANSFORM t = cmsCreateTransform(from, grey ? TYPE_GRAY_8 : TYPE_RGBA_8, to, grey ? TYPE_GRAY_8 : TYPE_RGBA_8, INTENT_PERCEPTUAL, grey ? cmsFLAGS_NOOPTIMIZE : cmsFLAGS_COPY_ALPHA);
  cmsCloseProfile(from);
  cmsCloseProfile(to);
  if (!t) return kh_done(r);
  uint8_t *out = malloc(held + 1), level[256];
  if (!out) abort();
  if (grey) {
    for (int i = 0; i < 256; i++) level[i] = (uint8_t)i;
    cmsDoTransform(t, level, level, 256);
  } else cmsDoTransformLineStride(t, pixels, out, w, h, w * 4, w * 4, 0, 0);
  cmsDeleteTransform(t);
  bool moved = false;
  for (size_t i = 0; i < held; i += 4) {
    if (grey) out[i] = out[i + 1] = out[i + 2] = level[pixels[i]];
    out[i + 3] = pixels[i + 3];
    for (int c = 0; c < 3; c++) moved |= abs(out[i + c] - pixels[i + c]) > 1;
  }
  size_t len;
  uint8_t *file = moved ? png(w, h, out, &len) : NULL;
  free(out);
  if (moved && !file) return kh_fail(r, 1, "it can't be written as a PNG");
  if (file) kh_put(r, file, len);
  free(file);
  return kh_done(r);
}

/* A PDF, which one thread reads at a time. */
int64_t kh_pdf_open(const uint8_t *s, size_t n) {
  kh_result *r = kh_result_new();
  FPDF_InitLibraryWithConfig(&(FPDF_LIBRARY_CONFIG){.version = 2});
  FPDF_DOCUMENT d = FPDF_LoadMemDocument64(s, n, NULL);
  if (!d) return kh_fail(r, 1, FPDF_GetLastError() == FPDF_ERR_PASSWORD ? "it's locked with a password" : "it can't be read");
  FPDF_CloseDocument(d);
  uint8_t *own = malloc(n + 1);
  if (!own) abort();
  memcpy(own, s, n);
  d = FPDF_LoadMemDocument64(own, n, NULL);
  kh_put_i64(r, (int64_t)(intptr_t)d);
  kh_put_i64(r, (int64_t)(intptr_t)own);
  kh_put_u32(r, (uint32_t)FPDF_GetPageCount(d));
  return kh_done(r);
}
void kh_pdf_close(int64_t d, int64_t own) {
  FPDF_CloseDocument((FPDF_DOCUMENT)(intptr_t)d);
  free((void *)(intptr_t)own);
}

/* What a page draws, to tell a scan's: the pixels per point of the finest image that covers it, and whether it draws anything
   else, a path, visible text, or an image that leaves part of the page bare. A scan's OCR text is invisible. */
typedef struct { float left, bottom, right, top; double x, y; bool any, other; } Scan;
static FS_MATRIX after(FS_MATRIX a, FS_MATRIX b) {
  return (FS_MATRIX){a.a * b.a + a.b * b.c, a.a * b.b + a.b * b.d, a.c * b.a + a.d * b.c, a.c * b.b + a.d * b.d, a.e * b.a + a.f * b.c + b.e, a.e * b.b + a.f * b.d + b.f};
}
static void look(Scan *s, FPDF_PAGE page, FPDF_PAGEOBJECT o, FS_MATRIX in) {
  FS_MATRIX m;
  unsigned w, h;
  switch (FPDFPageObj_GetType(o)) {
    case FPDF_PAGEOBJ_TEXT: s->other |= FPDFTextObj_GetTextRenderMode(o) != FPDF_TEXTRENDERMODE_INVISIBLE; return;
    case FPDF_PAGEOBJ_FORM:
      if (!FPDFPageObj_GetMatrix(o, &m)) { s->other = true; return; }
      for (int i = 0, n = FPDFFormObj_CountObjects(o); i < n; i++) look(s, page, FPDFFormObj_GetObject(o, (unsigned long)i), after(m, in));
      return;
    case FPDF_PAGEOBJ_IMAGE: {
      if (!FPDFPageObj_GetMatrix(o, &m) || !FPDFImageObj_GetImagePixelSize(o, &w, &h)) { s->other = true; return; }
      m = after(m, in);
      double x, y;
      /* Upright or turned a quarter, its pixels run along the page's axes. */
      if (m.b == 0 && m.c == 0) x = w / fabs(m.a), y = h / fabs(m.d);
      else if (m.a == 0 && m.d == 0) x = h / fabs(m.c), y = w / fabs(m.b);
      else { s->other = true; return; }
      double x0 = fmin(m.e, m.e + m.a + m.c), x1 = fmax(m.e, m.e + m.a + m.c), y0 = fmin(m.f, m.f + m.b + m.d), y1 = fmax(m.f, m.f + m.b + m.d);
      /* To within one of its pixels at each edge. */
      if ((x0 - s->left) * x > 1 || (y0 - s->bottom) * y > 1 || (s->right - x1) * x > 1 || (s->top - y1) * y > 1) { s->other = true; return; }
      s->x = s->any ? fmax(s->x, x) : x;
      s->y = s->any ? fmax(s->y, y) : y;
      s->any = true;
      return;
    }
    default: s->other = true;
  }
}
/* A page's pixels, to be freed. One that draws nothing but images that cover it, as a scan's does, is as large as its finest
   image's own pixels make it, as Acrobat's Export All Images gives it; any other is drawn `scale` pixels to a point. */
typedef struct { uint8_t *pixels, *file; size_t len; uint32_t w, h; } Sheet;
static const char *drawn(FPDF_DOCUMENT d, uint32_t index, double scale, Sheet *out) {
  FPDF_PAGE page = FPDF_LoadPage(d, (int)index);
  if (!page) return "a page can't be read";
  FS_RECTF box = {0};
  FPDF_GetPageBoundingBox(page, &box);
  Scan s = {.left = box.left, .bottom = box.bottom, .right = box.right, .top = box.top};
  for (int i = 0, n = FPDFPage_CountObjects(page); i < n; i++) look(&s, page, FPDFPage_GetObject(page, i), (FS_MATRIX){1, 0, 0, 1, 0, 0});
  double x = scale, y = scale;
  if (s.any && !s.other) {
    bool turned = FPDFPage_GetRotation(page) % 2;
    x = turned ? s.y : s.x;
    y = turned ? s.x : s.y;
  }
  double w = fmax(1, round(FPDF_GetPageWidthF(page) * x)), h = fmax(1, round(FPDF_GetPageHeightF(page) * y));
  FPDF_BITMAP to = NULL;
  if (w * h <= (double)MOST && (out->pixels = malloc((size_t)w * (size_t)h * 4))) {
    to = FPDFBitmap_CreateEx((int)w, (int)h, FPDFBitmap_BGRx, out->pixels, (int)w * 4);
    FPDFBitmap_FillRect(to, 0, 0, (int)w, (int)h, 0xffffffff);
    FPDF_RenderPageBitmap(to, page, 0, 0, (int)w, (int)h, 0, FPDF_REVERSE_BYTE_ORDER);
    FPDFBitmap_Destroy(to);
    for (size_t i = 3, n = (size_t)w * (size_t)h * 4; i < n; i += 4) out->pixels[i] = 255;
  }
  FPDF_ClosePage(page);
  out->w = (uint32_t)w;
  out->h = (uint32_t)h;
  return to ? NULL : "a page is too large";
}
static int written(void *own) {
  Sheet *s = own;
  s->file = png(s->w, s->h, s->pixels, &s->len);
  return 0;
}
/* The PNGs of up to 8 pages from `index` on. PDFium draws them one by one; writing them, which takes most of the time, is
   done at once. */
int64_t kh_pdf_pages(int64_t d, uint32_t index, uint32_t n, double scale) {
  kh_result *r = kh_result_new();
  Sheet all[8] = {0};
  thrd_t at[8];
  const char *why = n > 8 ? "too many pages" : NULL;
  for (uint32_t i = 0; i < n && !why; i++) why = drawn((FPDF_DOCUMENT)(intptr_t)d, index + i, scale, &all[i]);
  if (!why) {
    bool on[8];
    for (uint32_t i = 0; i < n; i++) if (!(on[i] = thrd_create(&at[i], written, &all[i]) == thrd_success)) written(&all[i]);
    for (uint32_t i = 0; i < n; i++) if (on[i]) thrd_join(at[i], NULL);
    for (uint32_t i = 0; i < n; i++) if (all[i].file) kh_put_text(r, all[i].file, all[i].len); else why = "a page can't be written as a PNG";
  }
  for (int i = 0; i < 8; i++) { free(all[i].pixels); free(all[i].file); }
  return why ? kh_fail(r, 1, why) : kh_done(r);
}
