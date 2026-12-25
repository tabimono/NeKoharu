/* The font Windows falls back on, asked of DirectWrite as fontique's `dwrite.rs` asks it. */
#include "../result.h"
#include "../../../../vendor/ui/win/dwrite_c.h" /* Microsoft declares it to C++ alone. */

/* A text on the stack, in one language. */
typedef struct { IDWriteTextAnalysisSource face; const wchar_t *text, *language; UINT32 n; } source;
static UINT32 left(IDWriteTextAnalysisSource *s, UINT32 at) { return at < ((source *)s)->n ? ((source *)s)->n - at : 0; }
static HRESULT STDMETHODCALLTYPE other(IDWriteTextAnalysisSource *, REFIID, void **out) { *out = nullptr; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE count(IDWriteTextAnalysisSource *) { return 1; }
static HRESULT STDMETHODCALLTYPE text_at(IDWriteTextAnalysisSource *s, UINT32 at, const WCHAR **out, UINT32 *n) {
  *n = left(s, at);
  *out = *n ? ((source *)s)->text + at : nullptr;
  return S_OK;
}
static HRESULT STDMETHODCALLTYPE text_before(IDWriteTextAnalysisSource *s, UINT32 at, const WCHAR **out, UINT32 *n) {
  *n = at <= ((source *)s)->n ? at : 0;
  *out = *n ? ((source *)s)->text : nullptr;
  return S_OK;
}
static DWRITE_READING_DIRECTION STDMETHODCALLTYPE direction(IDWriteTextAnalysisSource *) { return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT; }
static HRESULT STDMETHODCALLTYPE language_at(IDWriteTextAnalysisSource *s, UINT32 at, UINT32 *n, const WCHAR **out) {
  *n = left(s, at);
  *out = ((source *)s)->language;
  return S_OK;
}
static HRESULT STDMETHODCALLTYPE digits_at(IDWriteTextAnalysisSource *s, UINT32 at, UINT32 *n, void **out) {
  *n = left(s, at);
  *out = nullptr;
  return S_OK;
}
static const IDWriteTextAnalysisSourceVtbl calls = {other, count, count, text_at, text_before, direction, language_at, digits_at};

static void put_family(kh_result *r, IDWriteFont *font) {
  IDWriteFontFamily *family = nullptr;
  IDWriteLocalizedStrings *names = nullptr;
  wchar_t name[256];
  char own[768];
  int n = 0;
  if (SUCCEEDED(font->lpVtbl->GetFontFamily(font, &family)) && SUCCEEDED(family->lpVtbl->GetFamilyNames(family, &names)) && SUCCEEDED(names->lpVtbl->GetString(names, 0, name, 256)))
    n = WideCharToMultiByte(CP_UTF8, 0, name, -1, own, sizeof own, nullptr, nullptr);
  kh_put_text(r, own, n > 0 ? (size_t)n - 1 : 0);
  if (names) names->lpVtbl->Release(names);
  if (family) family->lpVtbl->Release(family);
}
/* The family the system sets `sample` in, in the language `lang`, which may be empty. */
int64_t kh_fonts_fallback(const uint8_t *lang, size_t ln, const uint8_t *sample, size_t sn) {
  kh_result *r = kh_result_new();
  IDWriteFactory3 *factory = nullptr;
  IDWriteFontCollection *fonts = nullptr;
  IDWriteFontFallback *fallback = nullptr;
  IDWriteFont *font = nullptr;
  if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, &UI_IID_IDWriteFactory3, (IUnknown **)&factory)) &&
      SUCCEEDED(factory->lpVtbl->GetSystemFontCollection(factory, &fonts, FALSE)) && SUCCEEDED(factory->lpVtbl->GetSystemFontFallback(factory, &fallback))) {
    wchar_t *text = kh_wide((const char *)sample, (int)sn), *language = kh_wide((const char *)lang, (int)ln);
    source s = {{&calls}, text, language, (UINT32)wcslen(text)};
    for (UINT32 at = 0; at < s.n && !font; at++) {
      UINT32 mapped = 0;
      float scale = 1;
      if (FAILED(fallback->lpVtbl->MapCharacters(fallback, &s.face, at, s.n - at, fonts, nullptr, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, &mapped, &font, &scale))) font = nullptr;
    }
    free(text);
    free(language);
  }
  if (font) { put_family(r, font); font->lpVtbl->Release(font); } else kh_put_u32(r, 0);
  if (fallback) fallback->lpVtbl->Release(fallback);
  if (fonts) fonts->lpVtbl->Release(fonts);
  if (factory) factory->lpVtbl->Release(factory);
  return kh_done(r);
}
