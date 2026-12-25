/* A page's elements, found by CSS selectors, over lexbor. */
#include "result.h"
#include <lexbor/css/css.h>
#include <lexbor/html/html.h>
#include <lexbor/selectors/selectors.h>
#include <stdlib.h>

typedef struct { lxb_html_document_t *page; lxb_css_memory_t *memory; lxb_css_selectors_t *rules; lxb_css_parser_t *parser; lxb_selectors_t *selectors; } kh_html;
#define HTML(h) ((kh_html *)(intptr_t)(h))
#define NODE(h) ((lxb_dom_node_t *)(intptr_t)(h))

int64_t kh_html_open(const uint8_t *text, size_t n) {
  kh_html *h = calloc(1, sizeof *h);
  if (!h || !(h->page = lxb_html_document_create()) || !(h->memory = lxb_css_memory_create()) || !(h->rules = lxb_css_selectors_create()) || !(h->parser = lxb_css_parser_create()) || !(h->selectors = lxb_selectors_create())) abort();
  if (lxb_css_memory_init(h->memory, 128) || lxb_css_selectors_init(h->rules) || lxb_css_parser_init(h->parser, NULL) || lxb_selectors_init(h->selectors)) abort();
  lxb_css_parser_memory_set(h->parser, h->memory);
  lxb_css_parser_selectors_set(h->parser, h->rules);
  lxb_selectors_opt_set(h->selectors, LXB_SELECTORS_OPT_MATCH_FIRST);
  /* As a browser reads it, which leaves what's in a <noscript> as text. */
  lxb_html_document_scripting_set(h->page, true);
  if (lxb_html_document_parse(h->page, text, n)) abort();
  return (int64_t)(intptr_t)h;
}
void kh_html_close(int64_t p) {
  kh_html *h = HTML(p);
  lxb_selectors_destroy(h->selectors, true);
  lxb_css_parser_destroy(h->parser, true);
  lxb_css_selectors_destroy(h->rules, true);
  lxb_css_memory_destroy(h->memory, true);
  lxb_html_document_destroy(h->page);
  free(h);
}

static lxb_status_t on_found(lxb_dom_node_t *node, lxb_css_selector_specificity_t spec, void *r) {
  (void)spec;
  kh_put_i64(r, (int64_t)(intptr_t)node);
  return LXB_STATUS_OK;
}
/* The elements `selector` finds in `node`, or in the whole page without one, in the page's order. */
int64_t kh_html_select(int64_t p, int64_t node, const uint8_t *selector, size_t n) {
  kh_html *h = HTML(p);
  kh_result *r = kh_result_new();
  lxb_css_selector_list_t *list = lxb_css_selectors_parse(h->parser, selector, n);
  if (!list) return kh_fail(r, 1, "a selector can't be read");
  lxb_selectors_find(h->selectors, node ? NODE(node) : lxb_dom_interface_node(h->page), list, on_found, r);
  lxb_css_memory_clean(h->memory);
  return kh_done(r);
}
/* An attribute's text, or nothing when the element hasn't it. */
int64_t kh_html_attr(int64_t node, const uint8_t *name, size_t n) {
  kh_result *r = kh_result_new();
  lxb_dom_attr_t *own = lxb_dom_element_attr_by_name(lxb_dom_interface_element(NODE(node)), name, n);
  size_t len = 0;
  const lxb_char_t *value = own ? lxb_dom_attr_value(own, &len) : NULL;
  if (own) kh_put_text(r, value ? value : (const lxb_char_t *)"", value ? len : 0);
  return kh_done(r);
}
int64_t kh_html_name(int64_t node) {
  kh_result *r = kh_result_new();
  size_t n = 0;
  const lxb_char_t *name = lxb_dom_element_local_name(lxb_dom_interface_element(NODE(node)), &n);
  kh_put(r, name, n);
  return kh_done(r);
}
int64_t kh_html_text(int64_t node) {
  kh_result *r = kh_result_new();
  size_t n = 0;
  lxb_char_t *text = lxb_dom_node_text_content(NODE(node), &n);
  if (text) { kh_put(r, text, n); lxb_dom_document_destroy_text(NODE(node)->owner_document, text); }
  return kh_done(r);
}
static lxb_status_t on_markup(const lxb_char_t *data, size_t n, void *r) { kh_put(r, data, n); return LXB_STATUS_OK; }
int64_t kh_html_markup(int64_t node) {
  kh_result *r = kh_result_new();
  lxb_html_serialize_tree_cb(NODE(node), on_markup, r);
  return kh_done(r);
}
/* The element it's in, or 0. */
int64_t kh_html_parent(int64_t node) {
  lxb_dom_node_t *own = NODE(node)->parent;
  return own && own->type == LXB_DOM_NODE_TYPE_ELEMENT ? (int64_t)(intptr_t)own : 0;
}
