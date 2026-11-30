/* audio_state: dump the audio-related hardware state of the running stock
 * firmware to \AUDSTATE.TXT (see patch.toml).  Same mechanics as ext_probe:
 * a UI-loop tick hook counts time and posts a disk-task message; the disk
 * task writes the file and always restores its current drive. */
#include "ghidra.h"

extern void FUN_00006fbc(void);                       /* ui_repeat_tick */
extern void dbg_printf(const char *fmt, ...);
extern u32  FUN_0000f76c(u32 type, void *data, u32 p3, u32 cb);
extern s32  FUN_0001a660(const char *drive);
extern s32  FUN_0001a190(char *name_out);
extern s32  FUN_0001aea8(const char *dir);
extern s32  FUN_0001b13c(const char *name, u32 mode);
extern s32  FUN_0001b1ec(const char *name, u32 attr);
extern s32  FUN_0001b0a0(s32 fd, const void *buf, u32 len);
extern s32  FUN_0001b0ec(s32 fd);
extern u32  FUN_00091ffa(char *buf, const char *fmt, ...);   /* sprintf */
extern const u32 ext_end_magic[], ext_end[];

#define STATE_MSG 0x45

__attribute__((section(".cave.state.boot")))
static bool ext_present(void)
{
    return ext_end_magic[0] == 0x41554453 && ext_end_magic[1] == 0x54415445
        && ext_end_magic[2] == (u32)ext_end_magic;
}

void state_tick(void);
void state_dump(void);

__attribute__((section(".cave.state.boot")))
void state_tick_hook(void)
{
    FUN_00006fbc();
    if (ext_present()) state_tick();
}

__attribute__((section(".cave.state.msg")))
void state_unknown_msg(const char *fmt, u32 type)
{
    if (type == STATE_MSG && ext_present()) { state_dump(); return; }
    dbg_printf(fmt, type);
}

static u32 ticks, dumps;

void state_tick(void)
{
    ticks++;                                       /* ~30 ms per tick */
    u32 h = MEM32(0x104e00);                       /* not inside IMPORT/EXPORT */
    bool file_screen = h >= 0x62000 && h < 0x66000;
    if (!file_screen && ((dumps == 0 && ticks >= 330) || (dumps == 1 && ticks >= 1000))) {
        dumps++;
        FUN_0000f76c(STATE_MSG, 0, 0, 0);
    }
}

static char rep[3072];
static u32 n;

static void add(const char *fmt, u32 a, u32 b, u32 c, u32 d, u32 e)
{
    if (n > sizeof rep - 120) return;
    FUN_00091ffa(rep + n, fmt, a, b, c, d, e);
    while (rep[n]) n++;
}

#define R32(a) MEM32(a)
#define R16(a) (*(volatile u16 *)(a))
#define R8(a)  (*(volatile u8 *)(a))

void state_dump(void)
{
    char drive[8];
    u32 i;
    n = 0;
    add("AUDSTATE v1 - stock DP-008EX, %d ticks (~30 ms) after boot, dump %d\r\n", ticks, dumps, 0, 0, 0);

    add("codec shadow 0x219a88 (reg: value)\r\n", 0, 0, 0, 0, 0);
    for (i = 0; i < 64; i++) {
        add("%02X:%04X%s", 0x40 + i, R16(0x219a88 + 2 * i), (u32)((i & 7) == 7 ? "\r\n" : " "), 0, 0);
    }
    add("codec qspi mode 0x219a84 = %02X\r\n", R8(0x219a84), 0, 0, 0, 0);

    add("GPIO  READ %08X OUT %08X EN %08X FUNC %08X\r\n",
        R32(0x80000000), R32(0x80000004), R32(0x80000008), R32(0x8000000c), 0);
    add("GPIO1 READ %08X OUT %08X EN %08X FUNC %08X\r\n",
        R32(0x800000b0), R32(0x800000b4), R32(0x800000b8), R32(0x800000bc), 0);
    add("GPIO_INT STAT %08X EN %08X  INTEN3 %08X\r\n", R32(0x800000c0), R32(0x800000c4),
        R32(0x800000e4), 0, 0);

    add("IIS1 %08X IIS2 %08X IIS3 %08X IIS4 %08X\r\n",
        R32(0x80000010), R32(0x80000014), R32(0x80000018), R32(0x8000001c), 0);
    add("EBU1CFG %08X EBU1RX %08X EBUTX1 %08X EBUTX2 %08X DATAIN %08X\r\n",
        R32(0x80000020), R32(0x80000024), R32(0x80000028), R32(0x8000002c), R32(0x80000030));
    add("INTEN %08X INTSTAT %08X AUDIOGLOB %04X BLOCKCTL %04X EBU2 %08X\r\n",
        R32(0x80000094), R32(0x80000098), R16(0x800000ce), R16(0x800000ca), R32(0x800000d0));
    add("DMACONFIG %02X PHASECFG %02X XTRIM %04X FREQMEAS %08X\r\n",
        R8(0x8000009f), R8(0x800000a3), R16(0x800000a6), R32(0x800000a8), 0);
    for (i = 0; i < 8; i++)
        add("INTPRI%d %08X%s", i + 1, R32(0x80000140 + 4 * i), (u32)((i & 3) == 3 ? "\r\n" : " "), 0, 0);
    add("INTBASE %02X SPURVEC %02X PLLCR %08X M2_188 %08X M2_18C %08X\r\n",
        R8(0x8000016b), R8(0x80000167), R32(0x80000180), R32(0x80000188), R32(0x8000018c));
    add("M2_190 %08X M2_198 %08X ADCONFIG %04X\r\n", R32(0x80000190), R32(0x80000198),
        R16(0x80000402), 0, 0);

    add("IMR %08X IPR %08X  MBAR_0C %02X SYPCR %02X\r\n", R32(0x40000044), R32(0x40000040),
        R8(0x4000000c), R8(0x40000001), 0);
    add("ICR 4C..57:", 0, 0, 0, 0, 0);
    for (i = 0; i < 12; i++) add(" %02X", R8(0x4000004c + i), 0, 0, 0, 0);
    add("\r\n", 0, 0, 0, 0, 0);
    add("TMR0 %04X TRR0 %04X TCN0 %04X  TMR1 %04X TRR1 %04X\r\n",
        R16(0x40000140), R16(0x40000144), R16(0x4000014c), R16(0x40000180), R16(0x40000184));
    add("QSPI QMR %04X QDLYR %04X QWR %04X QIR %04X\r\n",
        R16(0x40000400), R16(0x40000404), R16(0x40000408), R16(0x4000040c), 0);
    add("UART1 UMR? USR %02X UIMR? UBG1 %02X UBG2 %02X\r\n",
        R8(0x400001c4), R8(0x400001d8), R8(0x400001dc), 0, 0);
    add("DMA DCR0-3 %08X %08X %08X %08X\r\n",
        R32(0x40000308), R32(0x40000348), R32(0x40000388), R32(0x400003c8), 0);
    add("SRAM isr hooks e10 %08X e3c %08X  vec68 %08X\r\n",
        R32(0xa0000e10), R32(0xa0000e3c), R32(0xa0000110), 0, 0);
    add("END\r\n", 0, 0, 0, 0, 0);

    drive[0] = 0;
    if (FUN_0001a190(drive) < 0) drive[0] = 0;
    if (FUN_0001a660("C:") >= 0 && FUN_0001aea8("\\") >= 0) {
        s32 fd = FUN_0001b1ec("AUDSTATE.TXT", 2);
        if (fd < 0) fd = FUN_0001b13c("AUDSTATE.TXT", 0);
        if (fd >= 0) {
            FUN_0001b0a0(fd, rep, n);
            FUN_0001b0ec(fd);
        }
    }
    if (drive[0]) FUN_0001a660(drive);
}

__asm__(".section .at.0xa0fc,\"ax\"\n\tjsr state_tick_hook\n\t.previous");
__asm__(".section .at.0xfa40,\"ax\"\n\tjsr state_unknown_msg\n\t.previous");
