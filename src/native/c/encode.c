/* Pages as the image files an export writes: PNG by libpng, JPEG by libjpeg, WebP by libwebp, AVIF by libavif and rav1e, and
   JPEG XL by libjxl. */
#include "result.h"
#include <avif/avif.h>
#include <jxl/encode.h>
#include <setjmp.h>
#include <stdio.h>
#include <jpeglib.h>
#include <math.h>
#include <png.h>
#include <stdlib.h>
#include <string.h>
#include <webp/encode.h>
#include <zlib.h>

uint32_t kh_crc32(const uint8_t *s, size_t n) { return (uint32_t)crc32_z(0, s, n); }

static void png_bad(png_structp p, png_const_charp why) { *(const char **)png_get_error_ptr(p) = why; png_longjmp(p, 1); }
static void png_quiet(png_structp p, png_const_charp why) { (void)p; (void)why; }
static void png_out(png_structp p, png_bytep data, size_t n) { kh_put(png_get_io_ptr(p), data, n); }
static void png_done(png_structp p) { (void)p; }
static const char *as_png(kh_result *r, uint32_t w, uint32_t h, const uint8_t *px, int each) {
  static const int kinds[] = {0, PNG_COLOR_TYPE_GRAY, 0, PNG_COLOR_TYPE_RGB, PNG_COLOR_TYPE_RGBA};
  const char *why = NULL;
  png_structp p = png_create_write_struct(PNG_LIBPNG_VER_STRING, &why, png_bad, png_quiet);
  png_infop info = png_create_info_struct(p);
  if (!setjmp(png_jmpbuf(p))) {
    png_set_user_limits(p, 0x7fffffff, 0x7fffffff);
    png_set_write_fn(p, r, png_out, png_done);
    png_set_IHDR(p, info, w, h, 8, kinds[each], PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
    png_set_filter(p, PNG_FILTER_TYPE_BASE, PNG_ALL_FILTERS);
    png_set_compression_level(p, 6);
    png_write_info(p, info);
    for (uint32_t y = 0; y < h; y++) png_write_row(p, px + (size_t)y * w * (size_t)each);
    png_write_end(p, info);
  }
  png_destroy_write_struct(&p, &info);
  return why;
}

typedef struct { struct jpeg_error_mgr base; jmp_buf back; char why[JMSG_LENGTH_MAX]; } Jpeg;
static void jpeg_bad(j_common_ptr c) {
  Jpeg *e = (Jpeg *)c->err;
  e->base.format_message(c, e->why);
  longjmp(e->back, 1);
}
static const char *as_jpeg(kh_result *r, uint32_t w, uint32_t h, const uint8_t *px, int each, int quality) {
  static thread_local Jpeg e;
  struct jpeg_compress_struct c = {.err = jpeg_std_error(&e.base)};
  uint8_t *volatile out = NULL;
  unsigned long n = 0;
  e.base.error_exit = jpeg_bad;
  if (setjmp(e.back)) { jpeg_destroy_compress(&c); free(out); return e.why; }
  jpeg_create_compress(&c);
  jpeg_mem_dest(&c, (unsigned char **)&out, &n);
  c.image_width = w;
  c.image_height = h;
  c.input_components = each;
  c.in_color_space = each == 1 ? JCS_GRAYSCALE : JCS_RGB;
  jpeg_set_defaults(&c);
  jpeg_set_quality(&c, quality, TRUE);
  /* Colour as fine as the page: subsampled, a letter's coloured edge smears. */
  for (int i = 0; i < c.num_components; i++) c.comp_info[i].h_samp_factor = c.comp_info[i].v_samp_factor = 1;
  jpeg_start_compress(&c, TRUE);
  while (c.next_scanline < h) {
    JSAMPROW row = (JSAMPROW)(px + (size_t)c.next_scanline * w * (size_t)each);
    jpeg_write_scanlines(&c, &row, 1);
  }
  jpeg_finish_compress(&c);
  jpeg_destroy_compress(&c);
  kh_put(r, out, n);
  free(out);
  return NULL;
}

/* rav1e at speed 4, from quality to its quantizer as the ravif crate goes. */
static const char *as_avif(kh_result *r, uint32_t w, uint32_t h, const uint8_t *px, int each, int quality) {
  double q = quality / 100.0, x = q >= 0.82 ? (1 - q) * 2.6 : q > 0.25 ? 0.875 - 0.5 * q : 1 - q;
  avifImage *own = avifImageCreate(w, h, 8, AVIF_PIXEL_FORMAT_YUV444);
  avifEncoder *enc = avifEncoderCreate();
  if (!own || !enc) abort();
  own->yuvRange = AVIF_RANGE_FULL;
  own->colorPrimaries = AVIF_COLOR_PRIMARIES_BT709;
  own->transferCharacteristics = AVIF_TRANSFER_CHARACTERISTICS_SRGB;
  own->matrixCoefficients = AVIF_MATRIX_COEFFICIENTS_BT601;
  avifRGBImage rgb;
  avifRGBImageSetDefaults(&rgb, own);
  rgb.format = each == 4 ? AVIF_RGB_FORMAT_RGBA : AVIF_RGB_FORMAT_RGB;
  rgb.pixels = (uint8_t *)px;
  rgb.rowBytes = w * (uint32_t)each;
  enc->codecChoice = AVIF_CODEC_CHOICE_RAV1E;
  enc->speed = 4;
  enc->maxThreads = 2;
  enc->autoTiling = AVIF_TRUE;
  enc->minQuantizer = enc->maxQuantizer = enc->minQuantizerAlpha = enc->maxQuantizerAlpha = (int)lround(x * 63);
  avifRWData out = AVIF_DATA_EMPTY;
  avifResult e = avifImageRGBToYUV(own, &rgb);
  if (e == AVIF_RESULT_OK) e = avifEncoderWrite(enc, own, &out);
  if (e == AVIF_RESULT_OK) kh_put(r, out.data, out.size);
  avifRWDataFree(&out);
  avifEncoderDestroy(enc);
  avifImageDestroy(own);
  return e == AVIF_RESULT_OK ? NULL : avifResultToString(e);
}

static const char *as_jxl(kh_result *r, uint32_t w, uint32_t h, const uint8_t *px, int each, int quality) {
  JxlEncoder *enc = JxlEncoderCreate(NULL);
  if (!enc) abort();
  JxlEncoderFrameSettings *how = JxlEncoderFrameSettingsCreate(enc, NULL);
  JxlBasicInfo info;
  JxlColorEncoding color;
  const JxlPixelFormat form = {(uint32_t)each, JXL_TYPE_UINT8, JXL_LITTLE_ENDIAN, 0};
  JxlEncoderInitBasicInfo(&info);
  info.xsize = w;
  info.ysize = h;
  info.bits_per_sample = 8;
  info.num_color_channels = each == 1 ? 1 : 3;
  if (each == 4) { info.num_extra_channels = 1; info.alpha_bits = 8; }
  info.uses_original_profile = quality == 100;
  JxlColorEncodingSetToSRGB(&color, each == 1);
  bool ok = JxlEncoderFrameSettingsSetOption(how, JXL_ENC_FRAME_SETTING_EFFORT, 7) == JXL_ENC_SUCCESS &&
            JxlEncoderSetBasicInfo(enc, &info) == JXL_ENC_SUCCESS && JxlEncoderSetColorEncoding(enc, &color) == JXL_ENC_SUCCESS &&
            (quality == 100 ? JxlEncoderSetFrameLossless(how, JXL_TRUE) : JxlEncoderSetFrameDistance(how, JxlEncoderDistanceFromQuality((float)quality))) == JXL_ENC_SUCCESS &&
            JxlEncoderAddImageFrame(how, &form, px, (size_t)w * h * (size_t)each) == JXL_ENC_SUCCESS;
  JxlEncoderCloseInput(enc);
  JxlEncoderStatus state = ok ? JXL_ENC_NEED_MORE_OUTPUT : JXL_ENC_ERROR;
  uint8_t *some = malloc(1 << 20);
  if (!some) abort();
  while (state == JXL_ENC_NEED_MORE_OUTPUT) {
    uint8_t *next = some;
    size_t room = 1 << 20;
    state = JxlEncoderProcessOutput(enc, &next, &room);
    kh_put(r, some, (size_t)(next - some));
  }
  free(some);
  JxlEncoderDestroy(enc);
  return state == JXL_ENC_SUCCESS ? NULL : "libjxl couldn't write it";
}

/* RGBA pixels as a file of `kind`: a PNG, a JPEG, which is over white, a WebP, an AVIF or a JPEG XL, at a quality from 1 to 100,
   in the fewest channels that hold them exactly. */
int64_t kh_image_encode(uint8_t kind, uint32_t quality, uint32_t w, uint32_t h, const uint8_t *rgba, size_t held) {
  kh_result *r = kh_result_new();
  size_t n = (size_t)w * h;
  if (held != n * 4) return kh_fail(r, 1, "the pixels aren't the size said");
  bool clear = false, grey = true;
  for (size_t i = 0; i < n; i++) clear |= rgba[4 * i + 3] != 255;
  if (kind == 2) {
    uint8_t *out = NULL;
    size_t len = WebPEncodeRGBA(rgba, (int)w, (int)h, (int)w * 4, (float)quality, &out);
    if (len) kh_put(r, out, len);
    WebPFree(out);
    return len ? kh_done(r) : kh_fail(r, 1, "libwebp couldn't write it");
  }
  uint8_t *own = malloc(held + 1);
  if (!own) abort();
  for (size_t i = 0; i < n; i++) {
    const uint8_t *p = rgba + 4 * i;
    for (int c = 0; c < 3; c++) own[4 * i + c] = kind == 1 && clear ? (uint8_t)((p[c] * p[3] + 255 * (255 - p[3]) + 127) / 255) : p[c];
    own[4 * i + 3] = p[3];
    grey &= own[4 * i] == own[4 * i + 1] && own[4 * i + 1] == own[4 * i + 2];
  }
  if (kind == 1) clear = false;
  int each = clear ? 4 : grey && kind != 3 ? 1 : 3;
  if (each != 4) for (size_t i = 0; i < n; i++) for (int c = 0; c < each; c++) own[(size_t)each * i + (size_t)c] = own[4 * i + (size_t)c];
  const char *why = kind == 0 ? as_png(r, w, h, own, each) : kind == 1 ? as_jpeg(r, w, h, own, each, (int)quality) : kind == 3 ? as_avif(r, w, h, own, each, (int)quality) : as_jxl(r, w, h, own, each, (int)quality);
  free(own);
  return why ? kh_fail(r, 1, why) : kh_done(r);
}
