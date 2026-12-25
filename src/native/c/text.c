/* Unicode properties from ICU, the installed fonts from Fontconfig, and faces shaped, measured and
   outlined by HarfBuzz, all in font units. */
#include "result.h"
#include <ctype.h>
#include <fontconfig/fontconfig.h>
#include <hb-ot.h>
#include <hb-raster.h>
#include <hb.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unicode/udat.h>
#include <unicode/ubidi.h>
#include <unicode/ubrk.h>
#include <unicode/uchar.h>
#include <unicode/ucol.h>
#include <unicode/uldnames.h>
#include <unicode/ulistformatter.h>
#include <unicode/uloc.h>
#include <unicode/unumberformatter.h>
#include <unicode/upluralrules.h>
#include <unicode/uregex.h>
#include <unicode/unorm2.h>
#include <unicode/uscript.h>
#include <unicode/ustring.h>
#include <unicode/utext.h>
#include <unicode/utf8.h>

static char *terminated(const uint8_t *s, size_t n) {
  char *out = malloc(n + 1);
  if (!out) abort();
  if (n) memcpy(out, s, n);
  out[n] = 0;
  return out;
}
static uint32_t script_tag(UChar32 c) {
  UErrorCode e = U_ZERO_ERROR;
  const char *name = uscript_getShortName(uscript_getScript(c, &e));
  return name && strlen(name) == 4 ? hb_tag_from_string(name, 4) : HB_TAG('Z', 'z', 'z', 'z');
}

enum { WHITE = 1, ALPHABETIC = 2, IGNORABLE = 4, CONTROL = 8, PUNCTUATION = 16, UNMARKED = 32, WIDE = 64,
       BREAKS = 128, KEEPS = 256, ROTATED = 512, TURNS = 1024, JOINS = 2048, NUMERIC = 4096, UPPER = 8192,
       LOWER = 16384, TITLE = 32768, DIGIT = 65536 };

static uint32_t flags(UChar32 c) {
  uint32_t f = 0, gc = U_GET_GC_MASK(c);
  if (u_isUWhiteSpace(c)) f |= WHITE;
  if (u_isUAlphabetic(c)) f |= ALPHABETIC;
  if (u_hasBinaryProperty(c, UCHAR_DEFAULT_IGNORABLE_CODE_POINT)) f |= IGNORABLE;
  if (gc & U_GC_CC_MASK) f |= CONTROL;
  if (gc & U_GC_N_MASK) f |= NUMERIC;
  if (u_hasBinaryProperty(c, UCHAR_UPPERCASE)) f |= UPPER;
  if (u_hasBinaryProperty(c, UCHAR_LOWERCASE)) f |= LOWER;
  if (gc & U_GC_LT_MASK) f |= TITLE;
  int number = u_getIntPropertyValue(c, UCHAR_NUMERIC_TYPE);
  if (number == U_NT_DECIMAL || number == U_NT_DIGIT) f |= DIGIT;
  if (gc & U_GC_P_MASK) f |= PUNCTUATION;
  if (gc & (U_GC_Z_MASK | U_GC_CC_MASK | U_GC_CF_MASK | U_GC_CN_MASK)) f |= UNMARKED;
  int ea = u_getIntPropertyValue(c, UCHAR_EAST_ASIAN_WIDTH);
  if (ea == U_EA_WIDE || ea == U_EA_FULLWIDTH) f |= WIDE;
  int vo = u_getIntPropertyValue(c, UCHAR_VERTICAL_ORIENTATION);
  if (vo == U_VO_ROTATED) f |= ROTATED;
  if (vo == U_VO_TRANSFORMED_ROTATED) f |= TURNS;
  switch (u_getIntPropertyValue(c, UCHAR_LINE_BREAK)) {
  case U_LB_MANDATORY_BREAK: case U_LB_CARRIAGE_RETURN: case U_LB_LINE_FEED: case U_LB_NEXT_LINE: f |= BREAKS; break;
  case U_LB_AMBIGUOUS: case U_LB_ALPHABETIC: case U_LB_IDEOGRAPHIC: case U_LB_NUMERIC: case U_LB_HYPHEN: case U_LB_H2: case U_LB_H3:
  case U_LB_JL: case U_LB_JV: case U_LB_JT: case U_LB_CONDITIONAL_JAPANESE_STARTER: case U_LB_UNKNOWN: case U_LB_SURROGATE: f |= KEEPS; break;
  case U_LB_COMBINING_MARK: case U_LB_ZWJ: f |= JOINS; break;
  default: break;
  }
  return f;
}
/* Each character: its code point, its script's tag, its flags. */
int64_t kh_text_chars(const uint8_t *s, size_t n) {
  kh_result *r = kh_result_new();
  for (size_t i = 0; i < n;) {
    UChar32 c;
    U8_NEXT_OR_FFFD(s, i, n, c);
    kh_put_u32(r, (uint32_t)c);
    kh_put_u32(r, script_tag(c));
    kh_put_u32(r, flags(c));
  }
  return kh_done(r);
}
/* The byte offsets of the boundaries of `kind`, 0 graphemes and 1 lines, both ends included. */
int64_t kh_text_breaks(const uint8_t *s, size_t n, uint8_t kind) {
  static const struct { UBreakIteratorType type; const char *locale; } rules[] = {{UBRK_CHARACTER, "en"}, {UBRK_LINE, "en@lb=strict"}, {UBRK_WORD, "en"}};
  static thread_local UBreakIterator *kinds[3];
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  if (!kinds[kind]) kinds[kind] = ubrk_open(rules[kind].type, rules[kind].locale, nullptr, 0, &e);
  if (U_FAILURE(e)) return kh_fail(r, e, u_errorName(e));
  UText t = UTEXT_INITIALIZER;
  utext_openUTF8(&t, (const char *)s, (int64_t)n, &e);
  ubrk_setUText(kinds[kind], &t, &e);
  if (U_FAILURE(e)) return kh_fail(r, e, u_errorName(e));
  for (int32_t at = ubrk_first(kinds[kind]); at != UBRK_DONE; at = ubrk_next(kinds[kind])) {
    kh_put_u32(r, (uint32_t)at);
    if (kind == 2) kh_put_u32(r, ubrk_getRuleStatus(kinds[kind]) >= UBRK_WORD_NUMBER);
  }
  utext_close(&t);
  return kh_done(r);
}
/* The bidi level of each byte, then each paragraph's end and level. */
int64_t kh_text_bidi(const uint8_t *s, size_t n) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  UChar *wide = malloc((n + 1) * sizeof *wide);
  uint32_t *bytes = malloc((n + 2) * sizeof *bytes);
  if (!wide || !bytes) abort();
  int32_t units = 0;
  for (size_t i = 0; i < n;) {
    uint32_t at = (uint32_t)i;
    UChar32 c;
    U8_NEXT_OR_FFFD(s, i, n, c);
    int32_t from = units;
    UBool bad = false;
    U16_APPEND(wide, units, (int32_t)n + 1, c, bad);
    (void)bad;
    for (; from < units; from++) bytes[from] = at;
  }
  bytes[units] = (uint32_t)n;
  UBiDi *bidi = ubidi_open();
  ubidi_setPara(bidi, wide, units, UBIDI_DEFAULT_LTR, nullptr, &e);
  const UBiDiLevel *levels = units ? ubidi_getLevels(bidi, &e) : nullptr;
  int64_t res;
  if (U_FAILURE(e)) res = kh_fail(r, e, u_errorName(e));
  else {
    for (int32_t i = 0; i < units; i++)
      for (uint32_t b = bytes[i]; b < bytes[i + 1]; b++) kh_put_u8(r, levels[i]);
    /* A pair's first half takes no bytes above, so its second gives the character's level. */
    int32_t count = units ? ubidi_countParagraphs(bidi) : 0;
    for (int32_t i = 0; i < count; i++) {
      int32_t limit;
      UBiDiLevel level;
      ubidi_getParagraphByIndex(bidi, i, nullptr, &limit, &level, &e);
      kh_put_u32(r, bytes[limit]);
      kh_put_u8(r, level);
    }
    res = kh_done(r);
  }
  ubidi_close(bidi);
  free(wide);
  free(bytes);
  return res;
}
/* One character's compatibility decomposition. */
int64_t kh_text_nfkd(uint32_t c) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  UChar wide[64];
  char out[256];
  int32_t n = unorm2_getDecomposition(unorm2_getNFKDInstance(&e), (UChar32)c, wide, 64, &e), len = 0;
  if (U_SUCCESS(e) && n < 0) { n = 0; UBool bad = false; U16_APPEND(wide, n, 64, (UChar32)c, bad); (void)bad; }
  if (U_SUCCESS(e)) u_strToUTF8(out, sizeof out, &len, wide, n, &e);
  if (U_FAILURE(e)) return kh_fail(r, e, u_errorName(e));
  kh_put_text(r, out, (size_t)len);
  return kh_done(r);
}
/* The parts of a language tag, language, script and region, as written, then the script it's likeliest in. */
int64_t kh_text_language(const uint8_t *s, size_t n) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  char *tag = terminated(s, n), id[64] = "", part[64], likely[64] = "";
  int32_t used = 0;
  uloc_forLanguageTag(tag, id, sizeof id, &used, &e);
  free(tag);
  if (U_FAILURE(e)) id[0] = 0;
  int32_t (*parts[3])(const char *, char *, int32_t, UErrorCode *) = {uloc_getLanguage, uloc_getScript, uloc_getCountry};
  for (int i = 0; i < 3; i++) {
    e = U_ZERO_ERROR;
    int32_t len = parts[i](id, part, sizeof part, &e);
    kh_put_text(r, part, U_SUCCESS(e) && len > 0 ? (size_t)len : 0);
  }
  e = U_ZERO_ERROR;
  uloc_addLikelySubtags(id, likely, sizeof likely, &e);
  int32_t len = U_SUCCESS(e) ? uloc_getScript(likely, part, sizeof part, &e) : 0;
  kh_put_text(r, part, U_SUCCESS(e) && len > 0 ? (size_t)len : 0);
  return kh_done(r);
}

/* The language the desktop is in. */
int64_t kh_language(void) {
  kh_result *r = kh_result_new();
  kh_put_text(r, uloc_getDefault(), strlen(uloc_getDefault()));
  return kh_done(r);
}

static FcConfig *config(void) {
  static thread_local FcConfig *loaded;
#ifdef _WIN32
  /* The fonts of the computer and those of the user; there's no file of settings. */
  static const FcChar8 own[] = "<fontconfig><dir>WINDOWSFONTDIR</dir><dir>WINDOWSUSERFONTDIR</dir><cachedir>LOCAL_APPDATA_FONTCONFIG_CACHE</cachedir></fontconfig>";
  if (!loaded && (loaded = FcConfigCreate()) && !(FcConfigParseAndLoadFromMemory(loaded, own, true) && FcConfigBuildFonts(loaded))) { FcConfigDestroy(loaded); loaded = nullptr; }
#else
  if (!loaded) loaded = FcInitLoadConfigAndFonts();
#endif
  return loaded;
}
static void put_family(kh_result *r, FcPattern *p) {
  FcChar8 *name;
  if (FcPatternGetString(p, FC_FAMILY, 0, &name) == FcResultMatch) kh_put_text(r, name, strlen((char *)name));
  else kh_put_u32(r, 0);
}
/* Each installed font's family names, its own first. */
int64_t kh_fonts_installed(void) {
  kh_result *r = kh_result_new();
  FcFontSet *set = config() ? FcConfigGetFonts(config(), FcSetSystem) : nullptr;
  if (!set) return kh_fail(r, 1, "Fontconfig has no configuration");
  for (int i = 0; i < set->nfont; i++) {
    FcChar8 *name;
    uint32_t n = 0;
    while (FcPatternGetString(set->fonts[i], FC_FAMILY, (int)n, &name) == FcResultMatch) n++;
    kh_put_u32(r, n);
    for (uint32_t at = 0; at < n; at++) {
      FcPatternGetString(set->fonts[i], FC_FAMILY, (int)at, &name);
      kh_put_text(r, name, strlen((char *)name));
    }
  }
  return kh_done(r);
}
static int32_t number(FcPattern *p, const char *key, int32_t otherwise) {
  int v;
  return FcPatternGetInteger(p, key, 0, &v) == FcResultMatch ? v : otherwise;
}
/* The fonts nearest the family `name`, in Fontconfig's order, each its family, file, index, weight, width and slant,
   -1 where it says none: while they're of that family, or, `trim`med, all that add characters. */
int64_t kh_fonts_sorted(const uint8_t *s, size_t n, uint8_t trim) {
  kh_result *r = kh_result_new();
  if (!config()) return kh_fail(r, 1, "Fontconfig has no configuration");
  char *name = terminated(s, n);
  FcPattern *asked = FcPatternCreate();
  FcPatternAddString(asked, FC_FAMILY, (FcChar8 *)name);
  FcConfigSubstitute(config(), asked, FcMatchPattern);
  FcResult result = FcResultNoMatch;
  FcFontSet *set = FcFontSort(config(), asked, trim, nullptr, &result);
  for (int i = 0; set && result == FcResultMatch && i < set->nfont; i++) {
    FcPattern *font = FcFontRenderPrepare(config(), asked, set->fonts[i]);
    if (!font) continue;
    FcChar8 *family, *file;
    bool named = FcPatternGetString(font, FC_FAMILY, 0, &family) == FcResultMatch;
    if (named && !trim && strcmp((char *)family, name)) { FcPatternDestroy(font); break; }
    if (named && FcPatternGetString(font, FC_FILE, 0, &file) == FcResultMatch) {
      kh_put_text(r, family, strlen((char *)family));
      kh_put_text(r, file, strlen((char *)file));
      int32_t index = number(font, FC_INDEX, 0);
      kh_put_u32(r, index < 0 ? 0 : (uint32_t)index);
      kh_put_u32(r, (uint32_t)number(font, FC_WEIGHT, -1));
      kh_put_u32(r, (uint32_t)number(font, FC_WIDTH, -1));
      kh_put_u32(r, (uint32_t)number(font, FC_SLANT, -1));
    }
    FcPatternDestroy(font);
  }
  if (set) FcFontSetDestroy(set);
  FcPatternDestroy(asked);
  free(name);
  return kh_done(r);
}
#ifndef _WIN32 /* There it's `win/fonts.c`'s. */
/* The family the system sets the characters of `sample` in, in the language `lang`; either may be empty. */
int64_t kh_fonts_fallback(const uint8_t *lang, size_t ln, const uint8_t *sample, size_t sn) {
  kh_result *r = kh_result_new();
  if (!config()) return kh_fail(r, 1, "Fontconfig has no configuration");
  FcPattern *asked = FcPatternCreate();
  if (ln) {
    char *name = terminated(lang, ln);
    FcLangSet *set = FcLangSetCreate();
    FcLangSetAdd(set, (FcChar8 *)name);
    FcPatternAddLangSet(asked, FC_LANG, set);
    FcLangSetDestroy(set);
    free(name);
  }
  if (sn) {
    FcCharSet *set = FcCharSetCreate();
    for (size_t i = 0; i < sn;) {
      UChar32 c;
      U8_NEXT_OR_FFFD(sample, i, sn, c);
      FcCharSetAddChar(set, (FcChar32)c);
    }
    FcPatternAddCharSet(asked, FC_CHARSET, set);
    FcCharSetDestroy(set);
  }
  FcConfigSubstitute(config(), asked, FcMatchPattern);
  FcResult result = FcResultNoMatch;
  FcPattern *font = FcFontMatch(config(), asked, &result);
  if (font && result == FcResultMatch) put_family(r, font); else kh_put_u32(r, 0);
  if (font) FcPatternDestroy(font);
  FcPatternDestroy(asked);
  return kh_done(r);
}
#endif

static int16_t i16(const uint8_t *d) { return (int16_t)(d[0] << 8 | d[1]); }
static void free_face(void *face) { hb_face_destroy(face); }
/* Without a face's Apple layout, which Photoshop and DirectWrite leave out too: a Chinese face's `morx` swapped in the
   vertical forms of an ellipsis in horizontal text. */
static hb_blob_t *without_apple(hb_face_t *, hb_tag_t tag, void *face) {
  if (tag == HB_TAG('m', 'o', 'r', 'x') || tag == HB_TAG('m', 'o', 'r', 't')) return hb_blob_get_empty();
  return hb_face_reference_table(face, tag);
}
static void put_name(kh_result *r, hb_face_t *face) {
  unsigned count = 0, n = 256;
  char name[256] = "";
  const hb_ot_name_entry_t *names = hb_ot_name_list_names(face, &count);
  hb_language_t found = HB_LANGUAGE_INVALID, english = hb_language_from_string("en", -1);
  for (unsigned i = 0; i < count; i++) {
    if (names[i].name_id != HB_OT_NAME_ID_POSTSCRIPT_NAME) continue;
    if (found == HB_LANGUAGE_INVALID || names[i].language == english) found = names[i].language;
  }
  if (found == HB_LANGUAGE_INVALID) n = 0;
  else hb_ot_name_get_utf8(face, HB_OT_NAME_ID_POSTSCRIPT_NAME, found, &n, name);
  kh_put_text(r, name, n);
}
/* A face for good: its handle, PostScript name, width, slant (0 upright, 1 italic, 2 oblique by an angle), weight and
   variation axes. */
int64_t kh_faces_in(const uint8_t *path, size_t n) {
  kh_result *r = kh_result_new();
  char *name = terminated(path, n);
  hb_blob_t *file = hb_blob_create_from_file_or_fail(name);
  free(name);
  if (!file) return kh_fail(r, 1, "the font file can't be read");
  kh_put_u32(r, hb_face_count(file));
  hb_blob_destroy(file);
  return kh_done(r);
}
int64_t kh_face_open(const uint8_t *path, size_t n, uint32_t index) {
  kh_result *r = kh_result_new();
  char *name = terminated(path, n);
  hb_blob_t *file = hb_blob_create_from_file_or_fail(name);
  free(name);
  if (!file) return kh_fail(r, 1, "the font file can't be read");
  hb_face_t *face = hb_face_create(file, index);
  hb_blob_destroy(file);
  hb_blob_t *cmap = hb_face_reference_table(face, HB_TAG('c', 'm', 'a', 'p'));
  bool mapped = hb_blob_get_length(cmap) > 4;
  hb_blob_destroy(cmap);
  if (!mapped || !hb_face_get_glyph_count(face)) { hb_face_destroy(face); return kh_fail(r, 1, "the font file holds no usable face"); }
  hb_blob_t *apple[2] = {hb_face_reference_table(face, HB_TAG('m', 'o', 'r', 'x')), hb_face_reference_table(face, HB_TAG('m', 'o', 'r', 't'))};
  if (hb_blob_get_length(apple[0]) || hb_blob_get_length(apple[1])) {
    unsigned upem = hb_face_get_upem(face), glyphs = hb_face_get_glyph_count(face);
    face = hb_face_create_for_tables(without_apple, face, free_face);
    hb_face_set_index(face, index);
    hb_face_set_upem(face, upem);
    hb_face_set_glyph_count(face, glyphs);
  }
  hb_blob_destroy(apple[0]);
  hb_blob_destroy(apple[1]);

  float width = 1, angle = 0, weight = 400;
  uint8_t slant = 0;
  unsigned len;
  hb_blob_t *os2 = hb_face_reference_table(face, HB_TAG('O', 'S', '/', '2')), *head = hb_face_reference_table(face, HB_TAG('h', 'e', 'a', 'd'));
  const uint8_t *d = (const uint8_t *)hb_blob_get_data(os2, &len);
  if (len >= 78) {
    static const float widths[] = {0.5f, 0.5f, 0.625f, 0.75f, 0.875f, 1, 1.125f, 1.25f, 1.5f};
    uint16_t class = (uint16_t)i16(d + 6), selection = (uint16_t)i16(d + 62);
    width = class < 9 ? widths[class] : 2;
    weight = (uint16_t)i16(d + 4);
    if (selection & 1) slant = 1;
    else if (selection & 512) {
      hb_blob_t *post = hb_face_reference_table(face, HB_TAG('p', 'o', 's', 't'));
      unsigned pn;
      const uint8_t *p = (const uint8_t *)hb_blob_get_data(post, &pn);
      slant = 2;
      angle = pn >= 8 ? -((float)i16(p + 4) + (float)(uint16_t)i16(p + 6) / 65536) : 14;
      hb_blob_destroy(post);
    }
  } else {
    d = (const uint8_t *)hb_blob_get_data(head, &len);
    if (len >= 46) {
      if (d[45] & 2) slant = 1;
      if (d[45] & 1) weight = 700;
    }
  }
  hb_blob_destroy(os2);
  hb_blob_destroy(head);
  kh_put_i64(r, (int64_t)(intptr_t)face);
  put_name(r, face);
  kh_put_f32(r, width);
  kh_put_u8(r, slant);
  kh_put_f32(r, angle);
  kh_put_f32(r, weight);
  hb_ot_var_axis_info_t axes[32];
  unsigned count = 32;
  hb_ot_var_get_axis_infos(face, 0, &count, axes);
  kh_put_u32(r, count);
  for (unsigned i = 0; i < count; i++) {
    kh_put_u32(r, axes[i].tag);
    kh_put_f32(r, axes[i].min_value);
    kh_put_f32(r, axes[i].max_value);
    kh_put_f32(r, axes[i].default_value);
  }
  return kh_done(r);
}
static float metric(hb_font_t *font, hb_ot_metrics_tag_t tag) {
  hb_position_t v = 0;
  hb_ot_metrics_get_position_with_fallback(font, tag, &v);
  return (float)v;
}
/* An instance of a face, for good, at `axes`, each a tag and a value: its handle, units per em, ascent, descent, both
   from the baseline up, and the em box's centre: OpenType has a CJK face for vertical text set the box as its typo
   ascender and descender, which its ascent and descent, spaced for lines, can lie far outside. */
int64_t kh_font_open(int64_t handle, const uint8_t *axes, size_t n) {
  kh_result *r = kh_result_new();
  hb_face_t *face = (hb_face_t *)(intptr_t)handle;
  hb_font_t *font = hb_font_create(face);
  hb_variation_t at[32];
  unsigned count = 0;
  for (; (count + 1) * 8 <= n && count < 32; count++) {
    memcpy(&at[count].tag, axes + count * 8, 4);
    memcpy(&at[count].value, axes + count * 8 + 4, 4);
  }
  hb_font_set_variations(font, at, count);
  unsigned upem = hb_face_get_upem(face);
  hb_font_set_scale(font, (int)upem, (int)upem);
  float ascent = metric(font, HB_OT_METRICS_TAG_HORIZONTAL_ASCENDER), descent = metric(font, HB_OT_METRICS_TAG_HORIZONTAL_DESCENDER);
  float centre = (ascent + descent) / 2;
  unsigned len;
  hb_blob_t *os2 = hb_face_reference_table(face, HB_TAG('O', 'S', '/', '2'));
  const uint8_t *d = (const uint8_t *)hb_blob_get_data(os2, &len);
  if (len >= 72 && (i16(d + 68) || i16(d + 70))) centre = ((float)i16(d + 68) + (float)i16(d + 70)) / 2;
  hb_blob_destroy(os2);
  hb_font_make_immutable(font);
  kh_put_i64(r, (int64_t)(intptr_t)font);
  kh_put_f32(r, (float)upem);
  kh_put_f32(r, ascent);
  kh_put_f32(r, descent);
  kh_put_f32(r, centre);
  return kh_done(r);
}
/* The glyph a character maps to, 0 without one. */
uint32_t kh_font_glyph(int64_t font, uint32_t c) {
  hb_codepoint_t glyph = 0;
  return hb_font_get_nominal_glyph((hb_font_t *)(intptr_t)font, c, &glyph) ? glyph : 0;
}
/* `s` shaped, in visual order: each glyph, its cluster's byte, its advance along the line or down the column, its
   offsets up and right, and whether breaking there changes its shaping. `way` is 0 rightward, 1 leftward, 2 down;
   `script` 0 is guessed, and `feature` 0 turns none on. */
int64_t kh_font_shape(int64_t handle, const uint8_t *s, size_t n, uint8_t way, uint32_t script, uint32_t feature, float size) {
  static thread_local hb_buffer_t *buffer;
  if (!buffer) buffer = hb_buffer_create();
  hb_font_t *font = hb_font_create_sub_font((hb_font_t *)(intptr_t)handle);
  hb_font_set_ptem(font, size);
  hb_buffer_reset(buffer);
  hb_buffer_add_utf8(buffer, (const char *)s, (int)n, 0, (int)n);
  if (script) hb_buffer_set_script(buffer, hb_script_from_iso15924_tag(script));
  hb_buffer_set_direction(buffer, way == 2 ? HB_DIRECTION_TTB : way ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
  /* The language is left out, so the system's own doesn't change how a page is set. */
  hb_buffer_set_language(buffer, hb_language_from_string("und", -1));
  hb_buffer_guess_segment_properties(buffer);
  hb_feature_t on = {feature, 1, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END};
  static const char *const shapers[] = {"ot", nullptr};
  hb_shape_full(font, buffer, &on, feature ? 1 : 0, shapers);
  hb_font_destroy(font);
  kh_result *r = kh_result_new();
  unsigned count = hb_buffer_get_length(buffer);
  hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buffer, nullptr);
  hb_glyph_position_t *at = hb_buffer_get_glyph_positions(buffer, nullptr);
  for (unsigned i = 0; i < count; i++) {
    kh_put_u32(r, info[i].codepoint);
    kh_put_u32(r, info[i].cluster);
    kh_put_f32(r, way == 2 ? (float)abs(at[i].y_advance) : (float)at[i].x_advance);
    kh_put_f32(r, (float)at[i].x_offset);
    kh_put_f32(r, (float)at[i].y_offset);
    kh_put_u8(r, (hb_glyph_info_get_glyph_flags(&info[i]) & HB_GLYPH_FLAG_UNSAFE_TO_BREAK) != 0);
  }
  return kh_done(r);
}
/* Where `pattern` matches the text: each match's start, end, and characters composed. */
int64_t kh_text_matches(const uint8_t *s, size_t n, const uint8_t *pattern, size_t pattern_len) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  UText rule = UTEXT_INITIALIZER, text = UTEXT_INITIALIZER;
  utext_openUTF8(&rule, (const char *)pattern, (int64_t)pattern_len, &e);
  utext_openUTF8(&text, (const char *)s, (int64_t)n, &e);
  URegularExpression *regex = uregex_openUText(&rule, 0, nullptr, &e);
  uregex_setUText(regex, &text, &e);
  const UNormalizer2 *nfc = unorm2_getNFCInstance(&e);
  while (U_SUCCESS(e) && uregex_findNext(regex, &e)) {
    int64_t from = uregex_start64(regex, 0, &e), to = uregex_end64(regex, 0, &e);
    int32_t size = (int32_t)(to - from) + 1, len = 0;
    UChar *raw = malloc((size_t)size * sizeof *raw), *composed = malloc((size_t)size * 3 * sizeof *raw);
    char *out = malloc((size_t)size * 9);
    if (!raw || !composed || !out) abort();
    u_strFromUTF8(raw, size, &len, (const char *)s + from, (int32_t)(to - from), &e);
    len = unorm2_normalize(nfc, raw, len, composed, size * 3, &e);
    u_strToUTF8(out, size * 9, &size, composed, len, &e);
    kh_put_u32(r, (uint32_t)from);
    kh_put_u32(r, (uint32_t)to);
    kh_put_text(r, out, U_SUCCESS(e) ? (size_t)size : 0);
    free(raw), free(composed), free(out);
  }
  uregex_close(regex);
  utext_close(&rule);
  utext_close(&text);
  return U_FAILURE(e) ? kh_fail(r, (int32_t)e, u_errorName(e)) : kh_done(r);
}
/* A colour glyph drawn at `size` pixels an em: its left and top from its origin, right and down, its width and height, and
   its pixels with premultiplied alpha. Nothing for a glyph without colours of its own. */
int64_t kh_font_picture(int64_t handle, uint32_t glyph, float size) {
  hb_font_t *font = (hb_font_t *)(intptr_t)handle;
  hb_face_t *face = hb_font_get_face(font);
  kh_result *r = kh_result_new();
  bool any = hb_ot_color_glyph_has_paint(face, glyph) || hb_ot_color_glyph_get_layers(face, glyph, 0, nullptr, nullptr);
  if (!any && hb_ot_color_has_png(face)) {
    hb_blob_t *png = hb_ot_color_glyph_reference_png(font, glyph);
    any = hb_blob_get_length(png);
    hb_blob_destroy(png);
  }
  hb_glyph_extents_t e;
  if (!any || !hb_font_get_glyph_extents(font, glyph, &e)) return kh_done(r);
  float k = size / (float)hb_face_get_upem(face);
  int x0 = (int)floorf((float)e.x_bearing * k), x1 = (int)ceilf((float)(e.x_bearing + e.width) * k);
  int y0 = (int)floorf((float)(e.y_bearing + e.height) * k), y1 = (int)ceilf((float)e.y_bearing * k);
  if (x1 <= x0 || y1 <= y0 || x1 - x0 > 8192 || y1 - y0 > 8192) return kh_done(r);
  hb_raster_paint_t *paint = hb_raster_paint_create_or_fail();
  if (!paint) return kh_done(r);
  hb_raster_paint_set_transform(paint, k, 0, 0, k, 0, 0);
  hb_raster_extents_t area = {x0, y0, (unsigned)(x1 - x0), (unsigned)(y1 - y0), 0};
  hb_raster_paint_set_extents(paint, &area);
  hb_raster_image_t *image = hb_raster_paint_glyph_or_fail(paint, font, glyph) ? hb_raster_paint_render(paint) : nullptr;
  if (image) {
    hb_raster_image_get_extents(image, &area);
    const uint8_t *from = hb_raster_image_get_buffer(image);
    kh_put_u32(r, (uint32_t)area.x_origin);
    kh_put_u32(r, (uint32_t)(-area.y_origin - (int)area.height));
    kh_put_u32(r, area.width);
    kh_put_u32(r, area.height);
    /* Rows run up. */
    for (unsigned y = area.height; y-- > 0;)
      for (unsigned x = 0; x < area.width; x++) {
        const uint8_t *p = from + (size_t)y * area.stride + x * 4;
        kh_put(r, (uint8_t[]){p[2], p[1], p[0], p[3]}, 4);
      }
    hb_raster_image_destroy(image);
  }
  hb_raster_paint_destroy(paint);
  return kh_done(r);
}
static void verb(void *out, uint8_t v, int n, const float *at) {
  kh_put_u8(out, v);
  for (int i = 0; i < n; i++) kh_put_f32(out, at[i]);
}
static void move(hb_draw_funcs_t *, void *r, hb_draw_state_t *, float x, float y, void *) { verb(r, 1, 2, (float[]){x, y}); }
static void line(hb_draw_funcs_t *, void *r, hb_draw_state_t *, float x, float y, void *) { verb(r, 2, 2, (float[]){x, y}); }
static void quad(hb_draw_funcs_t *, void *r, hb_draw_state_t *, float a, float b, float x, float y, void *) { verb(r, 3, 4, (float[]){a, b, x, y}); }
static void cubic(hb_draw_funcs_t *, void *r, hb_draw_state_t *, float a, float b, float c, float d, float x, float y, void *) {
  verb(r, 4, 6, (float[]){a, b, c, d, x, y});
}
static void closed(hb_draw_funcs_t *, void *r, hb_draw_state_t *, void *) { verb(r, 5, 0, nullptr); }
/* A glyph's outline, y up from the baseline: 1 moves, 2 lines, 3 quadratics, 4 cubics, 5 closes. */
int64_t kh_font_outline(int64_t font, uint32_t glyph) {
  static thread_local hb_draw_funcs_t *pen;
  if (!pen) {
    pen = hb_draw_funcs_create();
    hb_draw_funcs_set_move_to_func(pen, move, nullptr, nullptr);
    hb_draw_funcs_set_line_to_func(pen, line, nullptr, nullptr);
    hb_draw_funcs_set_quadratic_to_func(pen, quad, nullptr, nullptr);
    hb_draw_funcs_set_cubic_to_func(pen, cubic, nullptr, nullptr);
    hb_draw_funcs_set_close_path_func(pen, closed, nullptr, nullptr);
  }
  kh_result *r = kh_result_new();
  hb_font_draw_glyph((hb_font_t *)(intptr_t)font, glyph, pen, r);
  return kh_done(r);
}

/* Whether Unicode has the character as a letter or a number. */
uint8_t kh_text_letter_or_number(uint32_t c) { return (U_MASK(u_charType((UChar32)c)) & (U_GC_L_MASK | U_GC_N_MASK)) != 0; }
/* The language of `s` as a translation names it: Chinese by its script, which its region implies, and another without a region
 * its language implies, as ja-JP is Japanese. Its tag, that without a region in
 * lower case, and its English name, empty when CLDR has none. */
int64_t kh_text_named(const uint8_t *s, size_t n) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  char *tag = terminated(s, n), id[64] = "", full[64] = "", part[16] = "", script[16] = "", own[64] = "", text[128] = "";
  UChar name[128];
  int32_t used = 0;
  uloc_forLanguageTag(tag, id, sizeof id, &used, &e);
  free(tag);
  uloc_getLanguage(id, part, sizeof part, &e);
  if ((size_t)used == n && !part[0]) {
    for (const char *t = "und\0und\0Unknown language\0"; *t; t += strlen(t) + 1) kh_put_text(r, t, strlen(t));
    return kh_done(r);
  }
  if (!strcmp(part, "zh")) {
    uloc_addLikelySubtags(id, full, sizeof full, &e);
    uloc_getScript(full, script, sizeof script, &e);
    snprintf(own, sizeof own, "zh_%s", script);
  } else uloc_minimizeSubtags(id, own, sizeof own, &e);
  uloc_getScript(own, script, sizeof script, &e);
  int32_t len = uloc_toLanguageTag(own, text, sizeof text, false, &e);
  kh_put_text(r, text, U_SUCCESS(e) && part[0] ? (size_t)len : 0);
  snprintf(text, sizeof text, script[0] ? "%s-%s" : "%s", part, script);
  for (char *c = text; *c; c++) *c = (char)tolower((unsigned char)*c);
  kh_put_text(r, text, strlen(text));
  /* A language CLDR doesn't name comes back as its code. */
  UErrorCode missing = U_ZERO_ERROR;
  len = uloc_getDisplayLanguage(own, "en", name, 128, &missing);
  ULocaleDisplayNames *names = uldn_open("en", ULDN_DIALECT_NAMES, &e);
  if (missing != U_USING_DEFAULT_WARNING && U_SUCCESS(missing)) len = uldn_localeDisplayName(names, own, name, 128, &e);
  else len = 0;
  uldn_close(names);
  int32_t bytes = 0;
  if (U_SUCCESS(e)) u_strToUTF8(text, sizeof text, &bytes, name, len, &e);
  kh_put_text(r, text, U_SUCCESS(e) ? (size_t)bytes : 0);
  return kh_done(r);
}

static void put_wide(kh_result *r, const UChar *s, int32_t len, UErrorCode e) {
  char text[512];
  int32_t bytes = 0;
  if (U_SUCCESS(e)) u_strToUTF8(text, sizeof text, &bytes, s, len, &e);
  kh_put_text(r, text, U_SUCCESS(e) ? (size_t)bytes : 0);
}
static void locale_of(const uint8_t *s, size_t n, char id[64]) {
  UErrorCode e = U_ZERO_ERROR;
  char *tag = terminated(s, n);
  uloc_forLanguageTag(tag, id, 64, NULL, &e);
  free(tag);
  if (U_FAILURE(e)) strcpy(id, "en");
}
/* The names of the languages `tags` holds, a space between two, as `Intl.DisplayNames` gives them in the language of `s`. */
int64_t kh_text_languages(const uint8_t *s, size_t n, const uint8_t *tags, size_t tags_n) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  char id[64];
  locale_of(s, n, id);
  ULocaleDisplayNames *names = uldn_open(id, ULDN_DIALECT_NAMES, &e);
  char *all = terminated(tags, tags_n);
  for (char *tag = all, *next; *tag; tag = next) {
    size_t len_tag = strcspn(tag, " ");
    next = tag + len_tag + (tag[len_tag] == ' ');
    tag[len_tag] = 0;
    UErrorCode own = e;
    char other[64];
    UChar name[128];
    uloc_forLanguageTag(tag, other, sizeof other, NULL, &own);
    int32_t len = uldn_localeDisplayName(names, other, name, 128, &own);
    put_wide(r, name, len, own);
  }
  uldn_close(names);
  free(all);
  return kh_done(r);
}
/* The name of the script of ISO 15924 code `code`, as `Intl.DisplayNames` gives it in the language of `s`. */
int64_t kh_text_script(const uint8_t *s, size_t n, const uint8_t *code, size_t code_n) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  char id[64];
  locale_of(s, n, id);
  ULocaleDisplayNames *names = uldn_open(id, ULDN_DIALECT_NAMES, &e);
  char *script = terminated(code, code_n);
  UChar name[128];
  int32_t len = uldn_scriptDisplayName(names, script, name, 128, &e);
  put_wide(r, name, len, e);
  uldn_close(names);
  free(script);
  return kh_done(r);
}
/* `s` in NFKC. */
int64_t kh_text_compatible(const uint8_t *s, size_t n) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  int32_t cap = (int32_t)n + 1, wide = 0;
  UChar *raw = malloc((size_t)cap * sizeof *raw), *out = malloc((size_t)cap * 18 * sizeof *out);
  u_strFromUTF8(raw, cap, &wide, (const char *)s, (int32_t)n, &e);
  int32_t len = unorm2_normalize(unorm2_getNFKCInstance(&e), raw, wide, out, cap * 18, &e);
  put_wide(r, out, len, e);
  free(raw);
  free(out);
  return kh_done(r);
}
/* How two texts are ordered in the language of `s`, without regard to case or marks, and numbers by value: -1, 0 or 1. */
int32_t kh_text_order(const uint8_t *s, size_t n, const uint8_t *a, size_t a_n, const uint8_t *b, size_t b_n) {
  static thread_local UCollator *order;
  static thread_local char held[64];
  UErrorCode e = U_ZERO_ERROR;
  char id[64];
  locale_of(s, n, id);
  if (!order || strcmp(held, id)) {
    ucol_close(order);
    order = ucol_open(id, &e);
    ucol_setStrength(order, UCOL_PRIMARY);
    ucol_setAttribute(order, UCOL_NUMERIC_COLLATION, UCOL_ON, &e);
    strcpy(held, id);
  }
  return order ? ucol_strcollUTF8(order, (const char *)a, (int32_t)a_n, (const char *)b, (int32_t)b_n, &e) : 0;
}
/* `value` as the language of `s` writes it by an ICU number skeleton. */
int64_t kh_text_number(const uint8_t *s, size_t n, const uint8_t *skeleton, size_t skeleton_n, double value) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  char id[64];
  UChar how[128], out[128];
  int32_t how_n = 0;
  locale_of(s, n, id);
  u_strFromUTF8(how, 128, &how_n, (const char *)skeleton, (int32_t)skeleton_n, &e);
  UNumberFormatter *f = unumf_openForSkeletonAndLocale(how, how_n, id, &e);
  UFormattedNumber *made = unumf_openResult(&e);
  unumf_formatDouble(f, value, made, &e);
  int32_t len = unumf_resultToString(made, out, 128, &e);
  put_wide(r, out, len, e);
  unumf_closeResult(made);
  unumf_close(f);
  return kh_done(r);
}
/* The day and time of a moment, short, in the user's time zone. */
int64_t kh_text_date(const uint8_t *s, size_t n, int64_t seconds) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  char id[64];
  UChar out[128];
  locale_of(s, n, id);
  UDateFormat *f = udat_open(UDAT_SHORT, UDAT_MEDIUM, id, nullptr, 0, nullptr, 0, &e);
  int32_t len = udat_format(f, (UDate)seconds * 1000.0, out, 128, nullptr, &e);
  put_wide(r, out, len, e);
  udat_close(f);
  return kh_done(r);
}
/* Two measures side by side, as hours and minutes are. */
int64_t kh_text_measures(const uint8_t *s, size_t n, const uint8_t *a, size_t a_n, const uint8_t *b, size_t b_n) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  char id[64];
  UChar first[128], second[128], out[256];
  int32_t lengths[2] = {0};
  locale_of(s, n, id);
  u_strFromUTF8(first, 128, &lengths[0], (const char *)a, (int32_t)a_n, &e);
  u_strFromUTF8(second, 128, &lengths[1], (const char *)b, (int32_t)b_n, &e);
  UListFormatter *f = ulistfmt_openForType(id, ULISTFMT_TYPE_UNITS, ULISTFMT_WIDTH_SHORT, &e);
  int32_t len = ulistfmt_format(f, (const UChar *const[]){first, second}, lengths, 2, out, 256, &e);
  put_wide(r, out, len, e);
  ulistfmt_close(f);
  return kh_done(r);
}
/* The plural `count` takes in the language of `s`: zero, one, two, few, many or other. */
int64_t kh_text_plural(const uint8_t *s, size_t n, double count) {
  kh_result *r = kh_result_new();
  UErrorCode e = U_ZERO_ERROR;
  char id[64];
  UChar out[32];
  locale_of(s, n, id);
  UPluralRules *rules = uplrules_open(id, &e);
  int32_t len = uplrules_select(rules, count, out, 32, &e);
  put_wide(r, out, len, e);
  uplrules_close(rules);
  return kh_done(r);
}
