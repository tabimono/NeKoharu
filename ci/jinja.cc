/* llama.cpp's Jinja engine behind one C function, built into the image as libkhjinja for chat templates. */
#include "jinja/lexer.h"
#include "jinja/parser.h"
#include "jinja/runtime.h"
#include "json.h"
#include <cstdlib>
#include <cstring>

extern "C" void ggml_abort(const char *, int, const char *, ...) { abort(); }

/* `source` rendered with the variables of the JSON object `vars`: text to free, or with `failed` set what went wrong. */
extern "C" __attribute__((visibility("default"))) char *kh_jinja_render(const char *source, const char *vars, int *failed) {
  *failed = 0;
  try {
    jinja::lexer lexer;
    auto tokens = lexer.tokenize(source);
    auto program = jinja::parse_from_tokens(tokens);
    jinja::context context(tokens.source);
    jinja::global_from_json(context, common_json::parse(vars), 0);
    jinja::runtime runtime(context);
    return strdup(jinja::runtime::gather_string_parts(runtime.execute(program))->as_string().str().c_str());
  } catch (const std::exception &e) {
    *failed = 1;
    return strdup(e.what());
  }
}
