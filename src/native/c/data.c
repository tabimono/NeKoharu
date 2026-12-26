/* Files built into the app: the dictionaries words break by, the interface's words and fonts, and its picture. */
#include "result.h"
#include <string.h>

static const uint8_t hyphens_af[] = {
#embed "../data/hyphens/af.bin"
};
static const uint8_t hyphens_as[] = {
#embed "../data/hyphens/as.bin"
};
static const uint8_t hyphens_be[] = {
#embed "../data/hyphens/be.bin"
};
static const uint8_t hyphens_bg[] = {
#embed "../data/hyphens/bg.bin"
};
static const uint8_t hyphens_bn[] = {
#embed "../data/hyphens/bn.bin"
};
static const uint8_t hyphens_ca[] = {
#embed "../data/hyphens/ca.bin"
};
static const uint8_t hyphens_cs[] = {
#embed "../data/hyphens/cs.bin"
};
static const uint8_t hyphens_da[] = {
#embed "../data/hyphens/da.bin"
};
static const uint8_t hyphens_de[] = {
#embed "../data/hyphens/de.bin"
};
static const uint8_t hyphens_el[] = {
#embed "../data/hyphens/el.bin"
};
static const uint8_t hyphens_en[] = {
#embed "../data/hyphens/en.bin"
};
static const uint8_t hyphens_es[] = {
#embed "../data/hyphens/es.bin"
};
static const uint8_t hyphens_et[] = {
#embed "../data/hyphens/et.bin"
};
static const uint8_t hyphens_fi[] = {
#embed "../data/hyphens/fi.bin"
};
static const uint8_t hyphens_fr[] = {
#embed "../data/hyphens/fr.bin"
};
static const uint8_t hyphens_gl[] = {
#embed "../data/hyphens/gl.bin"
};
static const uint8_t hyphens_gu[] = {
#embed "../data/hyphens/gu.bin"
};
static const uint8_t hyphens_hi[] = {
#embed "../data/hyphens/hi.bin"
};
static const uint8_t hyphens_hr[] = {
#embed "../data/hyphens/hr.bin"
};
static const uint8_t hyphens_hu[] = {
#embed "../data/hyphens/hu.bin"
};
static const uint8_t hyphens_is[] = {
#embed "../data/hyphens/is.bin"
};
static const uint8_t hyphens_it[] = {
#embed "../data/hyphens/it.bin"
};
static const uint8_t hyphens_ka[] = {
#embed "../data/hyphens/ka.bin"
};
static const uint8_t hyphens_kn[] = {
#embed "../data/hyphens/kn.bin"
};
static const uint8_t hyphens_ku[] = {
#embed "../data/hyphens/ku.bin"
};
static const uint8_t hyphens_la[] = {
#embed "../data/hyphens/la.bin"
};
static const uint8_t hyphens_lt[] = {
#embed "../data/hyphens/lt.bin"
};
static const uint8_t hyphens_ml[] = {
#embed "../data/hyphens/ml.bin"
};
static const uint8_t hyphens_mn[] = {
#embed "../data/hyphens/mn.bin"
};
static const uint8_t hyphens_mr[] = {
#embed "../data/hyphens/mr.bin"
};
static const uint8_t hyphens_nl[] = {
#embed "../data/hyphens/nl.bin"
};
static const uint8_t hyphens_no[] = {
#embed "../data/hyphens/no.bin"
};
static const uint8_t hyphens_or[] = {
#embed "../data/hyphens/or.bin"
};
static const uint8_t hyphens_pa[] = {
#embed "../data/hyphens/pa.bin"
};
static const uint8_t hyphens_pl[] = {
#embed "../data/hyphens/pl.bin"
};
static const uint8_t hyphens_pt[] = {
#embed "../data/hyphens/pt.bin"
};
static const uint8_t hyphens_ru[] = {
#embed "../data/hyphens/ru.bin"
};
static const uint8_t hyphens_sa[] = {
#embed "../data/hyphens/sa.bin"
};
static const uint8_t hyphens_sk[] = {
#embed "../data/hyphens/sk.bin"
};
static const uint8_t hyphens_sl[] = {
#embed "../data/hyphens/sl.bin"
};
static const uint8_t hyphens_sq[] = {
#embed "../data/hyphens/sq.bin"
};
static const uint8_t hyphens_sr[] = {
#embed "../data/hyphens/sr.bin"
};
static const uint8_t hyphens_sv[] = {
#embed "../data/hyphens/sv.bin"
};
static const uint8_t hyphens_ta[] = {
#embed "../data/hyphens/ta.bin"
};
static const uint8_t hyphens_te[] = {
#embed "../data/hyphens/te.bin"
};
static const uint8_t hyphens_tk[] = {
#embed "../data/hyphens/tk.bin"
};
static const uint8_t hyphens_tr[] = {
#embed "../data/hyphens/tr.bin"
};
static const uint8_t hyphens_uk[] = {
#embed "../data/hyphens/uk.bin"
};
static const uint8_t jieba[] = {
#embed "../data/jieba.txt"
};
static const uint8_t jieba_hmm[] = {
#embed "../data/jieba-hmm.txt"
};
static const uint8_t pyvi[] = {
#embed "../data/pyvi.crfsuite"
};
static const uint8_t pyvi_words[] = {
#embed "../data/pyvi-words.txt"
};

static const uint8_t agent_tools[] = {
#embed "../../agent/tools.json"
};
static const uint8_t hosted_models[] = {
#embed "../../hosted/models.json"
};
static const uint8_t locale_ar[] = {
#embed "../../../assets/locales/ar.json"
};
static const uint8_t icon[] = {
#embed "../../../assets/icon-128.png"
};
static const uint8_t font_plain[] = {
#embed "../../../assets/fonts/IBMPlexMono-Regular.ttf"
};
static const uint8_t font_medium[] = {
#embed "../../../assets/fonts/IBMPlexMono-Medium.ttf"
};
static const uint8_t font_semibold[] = {
#embed "../../../assets/fonts/IBMPlexMono-SemiBold.ttf"
};
static const uint8_t font_poster[] = {
#embed "../../../assets/fonts/Anton-Regular.ttf"
};
static const uint8_t locale_en_US[] = {
#embed "../../../assets/locales/en-US.json"
};
static const uint8_t locale_es_ES[] = {
#embed "../../../assets/locales/es-ES.json"
};
static const uint8_t locale_fr_FR[] = {
#embed "../../../assets/locales/fr-FR.json"
};
static const uint8_t locale_ja_JP[] = {
#embed "../../../assets/locales/ja-JP.json"
};
static const uint8_t locale_ko_KR[] = {
#embed "../../../assets/locales/ko-KR.json"
};
static const uint8_t locale_pt_BR[] = {
#embed "../../../assets/locales/pt-BR.json"
};
static const uint8_t locale_ru_RU[] = {
#embed "../../../assets/locales/ru-RU.json"
};
static const uint8_t locale_tr_TR[] = {
#embed "../../../assets/locales/tr-TR.json"
};
static const uint8_t locale_vi[] = {
#embed "../../../assets/locales/vi.json"
};
static const uint8_t locale_wuu[] = {
#embed "../../../assets/locales/wuu.json"
};
static const uint8_t locale_zh_CN[] = {
#embed "../../../assets/locales/zh-CN.json"
};
static const uint8_t locale_zh_TW[] = {
#embed "../../../assets/locales/zh-TW.json"
};

/* What runs the edit models on a rented GPU: this package's own way to stable-diffusion.cpp, and the Python around it. */
static const uint8_t cloud_draw[] = {
#embed "../../cloud/python/draw.py"
};
static const uint8_t cloud_on_modal[] = {
#embed "../../cloud/python/on_modal.py"
};
static const uint8_t cloud_on_kaggle[] = {
#embed "../../cloud/python/on_kaggle.py"
};
static const uint8_t cloud_diffusion_c[] = {
#embed "diffusion.c"
};
static const uint8_t cloud_stable_diffusion_h[] = {
#embed "stable-diffusion.h"
};
static const uint8_t cloud_result_c[] = {
#embed "result.c"
};
static const uint8_t cloud_result_h[] = {
#embed "result.h"
};
static const uint8_t suwayomi[] = {
#embed "../../../assets/suwayomi.jar"
};

#define ENTRY(name, data) {name, data, sizeof data}
static const struct { const char *name; const uint8_t *data; size_t len; } files[] = {
  ENTRY("hyphens/af", hyphens_af),
  ENTRY("hyphens/as", hyphens_as),
  ENTRY("hyphens/be", hyphens_be),
  ENTRY("hyphens/bg", hyphens_bg),
  ENTRY("hyphens/bn", hyphens_bn),
  ENTRY("hyphens/ca", hyphens_ca),
  ENTRY("hyphens/cs", hyphens_cs),
  ENTRY("hyphens/da", hyphens_da),
  ENTRY("hyphens/de", hyphens_de),
  ENTRY("hyphens/el", hyphens_el),
  ENTRY("hyphens/en", hyphens_en),
  ENTRY("hyphens/es", hyphens_es),
  ENTRY("hyphens/et", hyphens_et),
  ENTRY("hyphens/fi", hyphens_fi),
  ENTRY("hyphens/fr", hyphens_fr),
  ENTRY("hyphens/gl", hyphens_gl),
  ENTRY("hyphens/gu", hyphens_gu),
  ENTRY("hyphens/hi", hyphens_hi),
  ENTRY("hyphens/hr", hyphens_hr),
  ENTRY("hyphens/hu", hyphens_hu),
  ENTRY("hyphens/is", hyphens_is),
  ENTRY("hyphens/it", hyphens_it),
  ENTRY("hyphens/ka", hyphens_ka),
  ENTRY("hyphens/kn", hyphens_kn),
  ENTRY("hyphens/ku", hyphens_ku),
  ENTRY("hyphens/la", hyphens_la),
  ENTRY("hyphens/lt", hyphens_lt),
  ENTRY("hyphens/ml", hyphens_ml),
  ENTRY("hyphens/mn", hyphens_mn),
  ENTRY("hyphens/mr", hyphens_mr),
  ENTRY("hyphens/nl", hyphens_nl),
  ENTRY("hyphens/no", hyphens_no),
  ENTRY("hyphens/or", hyphens_or),
  ENTRY("hyphens/pa", hyphens_pa),
  ENTRY("hyphens/pl", hyphens_pl),
  ENTRY("hyphens/pt", hyphens_pt),
  ENTRY("hyphens/ru", hyphens_ru),
  ENTRY("hyphens/sa", hyphens_sa),
  ENTRY("hyphens/sk", hyphens_sk),
  ENTRY("hyphens/sl", hyphens_sl),
  ENTRY("hyphens/sq", hyphens_sq),
  ENTRY("hyphens/sr", hyphens_sr),
  ENTRY("hyphens/sv", hyphens_sv),
  ENTRY("hyphens/ta", hyphens_ta),
  ENTRY("hyphens/te", hyphens_te),
  ENTRY("hyphens/tk", hyphens_tk),
  ENTRY("hyphens/tr", hyphens_tr),
  ENTRY("hyphens/uk", hyphens_uk),
  ENTRY("agent/tools", agent_tools),
  ENTRY("hosted/models", hosted_models),
  ENTRY("locales/ar", locale_ar),
  ENTRY("icon", icon),
  ENTRY("suwayomi", suwayomi),
  ENTRY("cloud/draw.py", cloud_draw),
  ENTRY("cloud/on_modal.py", cloud_on_modal),
  ENTRY("cloud/on_kaggle.py", cloud_on_kaggle),
  ENTRY("cloud/diffusion.c", cloud_diffusion_c),
  ENTRY("cloud/stable-diffusion.h", cloud_stable_diffusion_h),
  ENTRY("cloud/result.c", cloud_result_c),
  ENTRY("cloud/result.h", cloud_result_h),
  ENTRY("fonts/IBMPlexMono-Regular", font_plain),
  ENTRY("fonts/IBMPlexMono-Medium", font_medium),
  ENTRY("fonts/IBMPlexMono-SemiBold", font_semibold),
  ENTRY("fonts/Anton-Regular", font_poster),
  ENTRY("locales/en-US", locale_en_US),
  ENTRY("locales/es-ES", locale_es_ES),
  ENTRY("locales/fr-FR", locale_fr_FR),
  ENTRY("locales/ja-JP", locale_ja_JP),
  ENTRY("locales/ko-KR", locale_ko_KR),
  ENTRY("locales/pt-BR", locale_pt_BR),
  ENTRY("locales/ru-RU", locale_ru_RU),
  ENTRY("locales/tr-TR", locale_tr_TR),
  ENTRY("locales/vi", locale_vi),
  ENTRY("locales/wuu", locale_wuu),
  ENTRY("locales/zh-CN", locale_zh_CN),
  ENTRY("locales/zh-TW", locale_zh_TW),
  ENTRY("jieba", jieba), ENTRY("jieba-hmm", jieba_hmm), ENTRY("pyvi", pyvi), ENTRY("pyvi-words", pyvi_words),
};
/* The file `name`; nothing for one there isn't. */
int64_t kh_data(const uint8_t *name, size_t n) {
  kh_result *r = kh_result_new();
  for (size_t i = 0; i < sizeof files / sizeof *files; i++)
    if (strlen(files[i].name) == n && !memcmp(files[i].name, name, n)) kh_put(r, files[i].data, files[i].len);
  return kh_done(r);
}
