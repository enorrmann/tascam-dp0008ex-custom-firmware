/* ghidra.h - lets you paste functions from decompiled/DP008E22_app.c into a
 * C patch with few edits.
 *
 *  - Ghidra types (undefined4, uint, byte, code ...) are typedef'd here.
 *  - Globals/functions keep their Ghidra names: declare them `extern` and the
 *    linker resolves FUN_xxxxxxxx / DAT_xxxxxxxx / s_..._xxxxxxxx /
 *    PTR_..._xxxxxxxx to the address in the name automatically.
 *  - What you MUST still fix by hand:
 *      * stack-shuffling artefacts (`*(undefined4 *)(puVar + -4) = 0x...;`
 *        are return addresses / pushed args: delete them and write the call
 *        with its real arguments);
 *      * CONCAT/SUB helpers, `_2_1_` partial accesses (use MEM8/MEM16);
 *      * functions returning pointers (see fw.h: return u32 instead);
 *      * `(*DAT_001009bc)()` calls through tables: declare
 *        `extern u32 (*DAT_001009bc)(void);`.
 */
#ifndef GHIDRA_H
#define GHIDRA_H
#include "fw.h"

typedef unsigned char   undefined;
typedef unsigned char   undefined1;
typedef unsigned short  undefined2;
typedef unsigned int    undefined3;
typedef unsigned int    undefined4;
typedef unsigned char   byte;
typedef unsigned short  ushort;
typedef unsigned int    uint;
typedef unsigned short  word;
typedef unsigned int    dword;
typedef void            code;
typedef int             int3;

#define CONCAT11(a, b) ((u16)(((u8)(a) << 8) | (u8)(b)))
#define CONCAT22(a, b) ((u32)(((u16)(a) << 16) | (u16)(b)))
#define CONCAT31(a, b) ((u32)(((u32)(a) << 8) | (u8)(b)))
#define SUB41(x, n)    ((u8)((u32)(x) >> ((n) * 8)))
#define SUB42(x, n)    ((u16)((u32)(x) >> ((n) * 8)))

#endif
