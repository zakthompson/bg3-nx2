// The game is compiled without frame pointers, so its stack doesn't show where one function's part ends. But like every C++ program
// it has a table that tells for each instruction where the caller's registers are (.eh_frame, in DWARF's language). At a call,
// which is all this is used for, the table has to be right, or exceptions wouldn't work. Translated code keeps the game's stack
// exactly as the original does.
#include "unwind.h"
#include "../include/bg3_cpu.h"
#include <string.h>

enum { NONE = INT32_MIN, HDR = 0x6474e550, ROWS = 4096 };
typedef struct { int32_t reg, off, kept[UNWIND_KEPT]; } Row; // the caller's sp is reg + off, the kept registers are below it
typedef struct { uint64_t pc; Row row; int ok; } Known;

static uint64_t uleb(const uint8_t **p) {
    uint64_t v = 0;
    for (int s = 0;; s += 7) {
        const uint8_t b = *(*p)++;
        if (s < 64) v |= (uint64_t)(b & 127) << s;
        if (!(b & 128)) return v;
    }
}
static int64_t sleb(const uint8_t **p) {
    int64_t v = 0;
    for (int s = 0;;) {
        const uint8_t b = *(*p)++;
        if (s < 64) v |= (int64_t)(b & 127) << s;
        s += 7;
        if (!(b & 128)) return b & 64 && s < 64 ? v | -((int64_t)1 << s) : v;
    }
}
static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static int32_t s32(const uint8_t *p) { return (int32_t)u32(p); }

static int index_of(uint64_t reg) { // DWARF's numbers
    return reg == 3 ? UNWIND_RBX : reg == 6 ? UNWIND_RBP : reg >= 12 && reg <= 15 ? UNWIND_R12 + (int)reg - 12 : -1;
}
typedef struct { int64_t code, data; uint64_t at, pc; Row row, first, kept[8]; int depth; } Machine;
// Runs instructions until the row for m->pc is complete. 0: something that isn't understood here.
static int run(Machine *m, const uint8_t *p, const uint8_t *end) {
    while (p < end && m->at <= m->pc) {
        const uint8_t op = *p++;
        uint64_t reg = op & 63;
        int k;
        switch (op >> 6) {
        case 1: m->at += reg * (uint64_t)m->code; continue;
        case 2: { const int64_t off = (int64_t)uleb(&p) * m->data; if ((k = index_of(reg)) >= 0) m->row.kept[k] = (int32_t)off; continue; }
        case 3: if ((k = index_of(reg)) >= 0) m->row.kept[k] = m->first.kept[k]; continue;
        }
        switch (op) {
        case 0x00: break;
        case 0x02: m->at += *p++ * (uint64_t)m->code; break;
        case 0x03: { uint16_t v; memcpy(&v, p, 2), p += 2; m->at += v * (uint64_t)m->code; break; }
        case 0x04: m->at += u32(p) * (uint64_t)m->code, p += 4; break;
        case 0x05: { reg = uleb(&p); const int64_t off = (int64_t)uleb(&p) * m->data; if ((k = index_of(reg)) >= 0) m->row.kept[k] = (int32_t)off; break; }
        case 0x06: if ((k = index_of(uleb(&p))) >= 0) m->row.kept[k] = m->first.kept[k]; break;
        case 0x07: case 0x08: if ((k = index_of(uleb(&p))) >= 0) m->row.kept[k] = NONE; break;
        case 0x0a: if (m->depth == 8) return 0; m->kept[m->depth++] = m->row; break;
        case 0x0b: if (!m->depth) return 0; m->row = m->kept[--m->depth]; break;
        case 0x0c: m->row.reg = (int32_t)uleb(&p), m->row.off = (int32_t)uleb(&p); break;
        case 0x0d: m->row.reg = (int32_t)uleb(&p); break;
        case 0x0e: m->row.off = (int32_t)uleb(&p); break;
        case 0x11: { reg = uleb(&p); const int64_t off = sleb(&p) * m->data; if ((k = index_of(reg)) >= 0) m->row.kept[k] = (int32_t)off; break; }
        case 0x12: m->row.reg = (int32_t)uleb(&p), m->row.off = (int32_t)(sleb(&p) * m->data); break;
        case 0x13: m->row.off = (int32_t)(sleb(&p) * m->data); break;
        case 0x2e: uleb(&p); break;
        default: return 0;
        }
    }
    return 1;
}
// The entry of the table that covers `pc`, by the sorted index before it.
static const uint8_t *entry_for(uint64_t pc) {
    for (int i = 0; i < bg3_elf_get_image_count(); i++) {
        const Bg3ElfImage *g = bg3_elf_get_image(i);
        if (pc - g->base >= g->map_size) continue;
        for (int k = 0; k < g->phnum; k++) {
            const uint8_t *ph = (const uint8_t *)(uintptr_t)(g->phdr_va + (uint64_t)k * g->phentsize);
            uint64_t va;
            if (u32(ph) != HDR) continue;
            memcpy(&va, ph + 16, 8);
            const uint8_t *hdr = (const uint8_t *)(uintptr_t)(g->base + va);
            if (hdr[0] != 1 || hdr[1] != 0x1b || hdr[2] != 3 || hdr[3] != 0x3b) return NULL; // all addresses relative, 4 bytes
            uint32_t low = 0, high = u32(hdr + 8);
            const int64_t want = (int64_t)(pc - (uint64_t)(uintptr_t)hdr);
            while (low < high) { // the first that begins behind pc
                const uint32_t mid = low + (high - low) / 2;
                if (s32(hdr + 12 + 8 * (uint64_t)mid) <= want) low = mid + 1;
                else high = mid;
            }
            return low ? hdr + s32(hdr + 12 + 8 * (uint64_t)(low - 1) + 4) : NULL;
        }
        return NULL;
    }
    return NULL;
}
static int row_for(uint64_t pc, Row *out) {
    const uint8_t *fde = entry_for(pc);
    if (!fde || u32(fde) == 0 || u32(fde) == UINT32_MAX || !u32(fde + 4)) return 0;
    const uint8_t *cie = fde + 4 - u32(fde + 4), *cie_end = cie + 4 + u32(cie), *fde_end = fde + 4 + u32(fde), *p = cie + 8;
    Machine m = {.pc = pc};
    const char *more;
    p++; // version
    more = (const char *)p, p += strlen(more) + 1;
    m.code = (int64_t)uleb(&p), m.data = sleb(&p), uleb(&p); // the last: the return address's number
    int kind = 0;
    if (*more == 'z') {
        const uint64_t n = uleb(&p);
        const uint8_t *after = p + n;
        for (more++; *more; more++) {
            if (*more == 'R') kind = *p++;
            else if (*more == 'L') p++;
            else if (*more == 'P') { const uint8_t how = *p++; p += (how & 7) == 3 ? 4 : (how & 7) == 4 || !(how & 7) ? 8 : 2; }
            else if (*more == 'S') return 0;
        }
        p = after;
    }
    if (kind != 0x1b) return 0;
    for (int k = 0; k < UNWIND_KEPT; k++) m.row.kept[k] = NONE;
    m.at = 0;
    if (!run(&m, p, cie_end)) return 0;
    m.first = m.row;
    p = fde + 8;
    m.at = (uint64_t)(uintptr_t)p + (uint64_t)(int64_t)s32(p);
    if (pc < m.at || pc - m.at >= u32(p + 4)) return 0;
    p += 8;
    const uint64_t n = uleb(&p);
    p += n;
    if (!run(&m, p, fde_end)) return 0;
    *out = m.row;
    return m.row.reg == 7 || index_of((uint64_t)m.row.reg) >= 0;
}
int bg3_unwind(Unwind *u) {
    static __thread Known *known;
    if (!known && !(known = __builtin_calloc(ROWS, sizeof *known))) return 0;
    Known *k = &known[(u->pc * 0x9e3779b97f4a7c15u) >> 52];
    if (k->pc != u->pc) k->pc = u->pc, k->ok = row_for(u->pc - 1, &k->row); // - 1: in the call, not behind it
    if (!k->ok) return 0;
    const uint64_t top = (k->row.reg == 7 ? u->sp : u->kept[index_of((uint64_t)k->row.reg)]) + (uint64_t)(int64_t)k->row.off;
    if (top <= u->sp || top < u->low + 8 || top > u->high || top & 7) return 0;
    for (int i = 0; i < UNWIND_KEPT; i++) {
        const uint64_t at = top + (uint64_t)(int64_t)k->row.kept[i];
        if (k->row.kept[i] == NONE) continue;
        if (at < u->low || at + 8 > u->high) return 0;
    }
    for (int i = 0; i < UNWIND_KEPT; i++)
        if (k->row.kept[i] != NONE) memcpy(&u->kept[i], (const void *)(uintptr_t)(top + (uint64_t)(int64_t)k->row.kept[i]), 8);
    memcpy(&u->pc, (const void *)(uintptr_t)(top - 8), 8);
    u->sp = top;
    return 1;
}
