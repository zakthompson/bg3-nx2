#pragma once
// For the checks that are put into the game's translated code: assembler text that keeps the game's registers around a call to C.
// They are in x0 to x15 and v0 to v15, of which a C function may change most; so all are kept. x16, x17, x22 and x23 are the
// translator's own and free there.
#ifdef __APPLE__
#define SYM(s) "_" s
#define LOAD(r, s) "adrp x16, _" s "@PAGE\n ldr " r ", [x16, _" s "@PAGEOFF]\n"
#else
#define SYM(s) s
#define LOAD(r, s) "adrp x16, " s "\n ldr " r ", [x16, :lo12:" s "]\n"
#endif
#define KEEP                                                                                                                       \
    "sub sp, sp, #656\n"                                                                                                           \
    "stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x8, x9, [sp, #64]\n"           \
    "stp x10, x11, [sp, #80]\n stp x12, x13, [sp, #96]\n stp x14, x15, [sp, #112]\n str x30, [sp, #128]\n"                         \
    "stp q0, q1, [sp, #144]\n stp q2, q3, [sp, #176]\n stp q4, q5, [sp, #208]\n stp q6, q7, [sp, #240]\n"                          \
    "stp q8, q9, [sp, #272]\n stp q10, q11, [sp, #304]\n stp q12, q13, [sp, #336]\n stp q14, q15, [sp, #368]\n"                    \
    "stp q16, q17, [sp, #400]\n stp q18, q19, [sp, #432]\n stp q20, q21, [sp, #464]\n stp q22, q23, [sp, #496]\n"                  \
    "stp q24, q25, [sp, #528]\n stp q26, q27, [sp, #560]\n stp q28, q29, [sp, #592]\n stp q30, q31, [sp, #624]\n"
#define BRING_BACK                                                                                                                 \
    "ldp q0, q1, [sp, #144]\n ldp q2, q3, [sp, #176]\n ldp q4, q5, [sp, #208]\n ldp q6, q7, [sp, #240]\n"                          \
    "ldp q8, q9, [sp, #272]\n ldp q10, q11, [sp, #304]\n ldp q12, q13, [sp, #336]\n ldp q14, q15, [sp, #368]\n"                    \
    "ldp q16, q17, [sp, #400]\n ldp q18, q19, [sp, #432]\n ldp q20, q21, [sp, #464]\n ldp q22, q23, [sp, #496]\n"                  \
    "ldp q24, q25, [sp, #528]\n ldp q26, q27, [sp, #560]\n ldp q28, q29, [sp, #592]\n ldp q30, q31, [sp, #624]\n"                  \
    "ldp x0, x1, [sp]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x8, x9, [sp, #64]\n"           \
    "ldp x10, x11, [sp, #80]\n ldp x12, x13, [sp, #96]\n ldp x14, x15, [sp, #112]\n ldr x30, [sp, #128]\n"                         \
    "add sp, sp, #656\n"
