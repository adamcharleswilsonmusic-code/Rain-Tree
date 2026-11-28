/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef FM1_CHERRY_SCENE_H
#define FM1_CHERRY_SCENE_H

#include <stdint.h>

void cherry_scene_init(void);
void cherry_scene_draw(uint16_t *pixels, uint32_t now_ms,
                       const uint32_t last_hit_ms[8], const uint8_t strengths[8],
                       int rain);
/* Exact audio scheduler feed. A strength of zero clears its slot. */
void cherry_scene_set_drop(unsigned slot, unsigned branch, uint32_t start_ms,
                           uint32_t impact_ms, uint8_t strength, uint8_t origin);
/* Alternative for sources with only the next arrival time per branch. */
void cherry_scene_drops(const uint32_t due_ms[8]);
#endif
