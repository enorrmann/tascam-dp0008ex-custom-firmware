/* fw.h - helpers for C patches (fwkit).  See FWKIT.md.
 *
 * ABI of the stock firmware (GCC, ColdFire V2 / MCF5249):
 *   - arguments on the stack, pushed right to left, each widened to 32 bit
 *   - result in %d0 (pointers too!)
 *   - %d0/%d1/%a0/%a1 are scratch, everything else is callee-saved
 * m68k-linux-gnu-gcc uses the same convention, EXCEPT that it may expect
 * pointer results in %a0.  Therefore:
 *   - declare firmware functions that return pointers as returning uint32_t
 *     and cast;
 *   - functions the firmware calls must return integers (uint32_t), never
 *     pointers.
 */
#ifndef FW_H
#define FW_H

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef signed char        s8;
typedef short              s16;
typedef int                s32;
typedef u32                uintptr_t;
typedef unsigned char      bool;
#define true  1
#define false 0
#define NULL  ((void *)0)

#define FW_STR_(x) #x
#define FW_STR(x)  FW_STR_(x)

/* Raw memory access at an absolute RAM address. */
#define MEM8(a)   (*(volatile u8  *)(a))
#define MEM16(a)  (*(volatile u16 *)(a))
#define MEM32(a)  (*(volatile u32 *)(a))

/* Replace the firmware function at ADDR: writes `jmp fn` (6 bytes) over its
 * entry.  Add an [[expect]] for those 6 bytes in patch.toml. */
#define FW_REPLACE(addr, fn) \
    __asm__(".section .at." #addr ",\"ax\"\n\tjmp " #fn "\n\t.previous")

/* Redirect one call site: overwrites the instruction(s) at ADDR (6 bytes
 * for jsr abs.l) with `jsr fn`. */
#define FW_CALL_AT(addr, fn) \
    __asm__(".section .at." #addr ",\"ax\"\n\tjsr " #fn "\n\t.previous")

/* Store a 32-bit pointer to fn at ADDR (function-pointer tables). */
#define FW_PTR_AT(addr, fn) \
    __asm__(".section .at." #addr ",\"a\"\n\t.long " #fn "\n\t.previous")

/* Declare a firmware function/variable located at a fixed address without
 * editing symbols.txt:  FW_SYMBOL(my_name, 0x2e3c8); */
#define FW_SYMBOL(name, addr) \
    __asm__(".globl " #name "\n\t.set " #name ", " #addr)

/* Place an object in a specific cave/address instead of letting the
 * allocator choose:  FW_AT(0x56d4) void f(void) {...}  */
#define FW_AT(addr) __attribute__((section(".at." #addr), used))

/* Interrupt mask helpers (ColdFire).  DANGEROUS: masking interrupts for more
 * than a few instructions breaks the link to the audio DSP ("FX Rx Failed").
 * The build refuses code that touches %sr unless patch.toml sets
 * allow_sr = "reason". */
static inline u16 fw_irq_save(void)
{
    u16 sr;
    __asm__ volatile ("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d"(sr) :: "memory");
    return sr;
}
static inline void fw_irq_restore(u16 sr)
{
    __asm__ volatile ("move.w %0,%%sr" :: "d"(sr) : "memory");
}

#endif
