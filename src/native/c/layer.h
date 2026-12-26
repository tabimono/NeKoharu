/* A pet's place on Wayland, where the compositor gives apps layers: `float.c` asks for one first. */
#pragma once
#include "result.h"
typedef struct layer layer;
/* None where the compositor has no layers, as GNOME's. */
layer *layer_open(void);
void layer_close(layer *l);
/* As `kh_float_input`, `kh_float_screens` and `kh_float_show`. */
int64_t layer_input(layer *l);
int64_t layer_screens(layer *l);
void layer_show(layer *l, int32_t x, int32_t y, int32_t cx, int32_t cy, uint32_t cw, uint32_t ch, const uint8_t *pixels);
