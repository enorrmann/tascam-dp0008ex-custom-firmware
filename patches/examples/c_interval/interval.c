/* Example C patch: FUN_0000879c (Repeat Int setter) rewritten in C.
 *
 * Original (decompiled/DP008E22_app.c):
 *
 *   undefined1 FUN_0000879c(ushort param_1) {
 *     uVar1 = *(ushort *)(DAT_002fb110 + 0x10);
 *     if (param_1 < 10) { param_1 = 10; ... }
 *     ...
 *     if (uVar1 == 0)            (*DAT_00100968)(0);
 *     else if (param_1 == 0)     (*DAT_00100968)(1);
 *     return 1;
 *   }
 *
 * Ghidra names are kept on purpose: the linker resolves DAT_002fb110 and
 * DAT_00100968 from the address embedded in the name.
 */
#include "ghidra.h"

extern u32 DAT_002fb110;                 /* song_ptr */
extern void (*DAT_00100968)(u32 flag);   /* tp_repeat_cont_ptr */

#define MIN_INTERVAL 0                   /* stock: 10 (1.0 s) */
#define MAX_INTERVAL 99

/* firmware calls this with a 16-bit argument widened to 32 bit;
 * return value is a byte (changed?) -> return u32 */
u32 ui_set_interval_c(u32 arg)
{
    ushort param_1 = (ushort)arg;
    ushort uVar1 = *(ushort *)(DAT_002fb110 + 0x10);

    if (param_1 < MIN_INTERVAL) param_1 = MIN_INTERVAL;
    if (param_1 > MAX_INTERVAL) param_1 = MAX_INTERVAL;
    *(ushort *)(DAT_002fb110 + 0x10) = param_1;
    if (uVar1 == param_1)
        return 0;
    if (uVar1 == 0)
        (*DAT_00100968)(0);
    else if (param_1 == 0)
        (*DAT_00100968)(1);
    return 1;
}

FW_REPLACE(0x879c, ui_set_interval_c);
