#pragma once
#include <stdint.h>
// Whether a conversation or a scene has the camera; see conversation.c.
int bg3_conversation_code(const uint8_t *meta, uint32_t fns, uint8_t *code, uint64_t code_size, uint64_t runs_at, uint64_t moved);
int bg3_conversation_on(void);
int bg3_party_has(const void *who); // whether this is the figure of a member of the party (the root of its parts: bg3_people_root)
int bg3_conversation_rate(int cap); // the pictures per second to hold now, if `cap` is the limit
