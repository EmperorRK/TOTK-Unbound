// Functions written in assembly, for both object formats: Apple's puts an underscore before every C name and has neither
// .type nor .size.
#pragma once

#define PLAT_ASM_TEXT_(x) #x
#define PLAT_ASM_TEXT(x) PLAT_ASM_TEXT_(x)
#define PLAT_ASM_NAME(name) PLAT_ASM_TEXT(__USER_LABEL_PREFIX__) name   // as the linker knows it; name is a string
#ifdef __APPLE__
#define PLAT_ASM_TYPE(name) ""
#define PLAT_ASM_END(name) ""
// A second name inside a function. Without this the linker takes it for the start of another one, which it may move or drop
#define PLAT_ASM_INSIDE(name) ".globl " PLAT_ASM_NAME(name) "\n.alt_entry " PLAT_ASM_NAME(name) "\n" PLAT_ASM_NAME(name) ":\n"
#else
#define PLAT_ASM_TYPE(name) ".type " name ", %function\n"
#define PLAT_ASM_END(name) ".size " name ", . - " name "\n"
#define PLAT_ASM_INSIDE(name) ".globl " PLAT_ASM_NAME(name) "\n" PLAT_ASM_NAME(name) ":\n"
#endif
#define PLAT_ASM_START(name) \
    ".text\n.p2align 4\n.globl " PLAT_ASM_NAME(name) "\n" PLAT_ASM_TYPE(name) PLAT_ASM_NAME(name) ":\n"
