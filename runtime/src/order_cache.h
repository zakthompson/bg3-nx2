#pragma once
#include <stdint.h>
// What vk_index.c has worked out for a model, kept in a file, so that it is worked out once and not after each loading.
// For one thread. BG3_ORDER_CACHE is the file; without it, or if it can't be used, nothing is ever found.
typedef struct { uint64_t a, b; } OrderKey; // hashes of all that the result depends on
enum { ORDER_CACHE_NONE = 0, ORDER_CACHE_FOUND = 1, ORDER_CACHE_NOT_WORTH_IT = 2 };
// `out` has room for `room` bytes; *size is how many there are.
int bg3_order_cache_get(OrderKey key, void *out, uint32_t room, uint32_t *size, uint32_t *before, uint32_t *after);
void bg3_order_cache_put(OrderKey key, const void *data, uint32_t size, uint32_t before, uint32_t after); // size 0: not worth it
void bg3_order_cache_flush(void); // to be called when there is nothing else to do
extern unsigned bg3_order_cache_asked, bg3_order_cache_known;
