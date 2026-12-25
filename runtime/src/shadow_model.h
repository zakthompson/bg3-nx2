#pragma once
#include <stdint.h>
// Models with fewer triangles for shadow maps, made of the vertices they have; see shadow_model.c.
typedef struct ShadowModel ShadowModel;
// `position` has three floats for each vertex. NULL if there isn't enough memory or a position isn't a number.
ShadowModel *bg3_shadow_model(const float *position, uint32_t vertices, const uint32_t *index, uint32_t count);
// Goes on until nothing more can go without an error above `error`, in the model's own units. Returns how many indices are left.
// To be called with growing errors.
uint32_t bg3_shadow_model_to(ShadowModel *m, float error);
const uint32_t *bg3_shadow_model_index(const ShadowModel *m);
void bg3_shadow_model_free(ShadowModel *m);
