#pragma once
// Who called whom in the game, told by the tables that it carries for its own exceptions; see unwind.c.
#include <stddef.h>
#include <stdint.h>
enum { UNWIND_RBX, UNWIND_RBP, UNWIND_R12, UNWIND_R13, UNWIND_R14, UNWIND_R15, UNWIND_KEPT };
typedef struct {
    uint64_t pc, sp, kept[UNWIND_KEPT]; // pc: a return address; the registers as they will be when it is reached
    uint64_t low, high;                 // the stack
} Unwind;
// Goes on to the function's caller. 0 if there is no table for `pc` or it can't be followed; then `u` stays as it was.
int bg3_unwind(Unwind *u);
