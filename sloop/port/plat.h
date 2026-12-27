/* SPDX-License-Identifier: GPL-3.0-only
 * SLOOP on the DP-008EX: what SLOOP's core (core/, the FM-1's portable sources) expects from the FM-1's HAL,
 * on this kernel.  Included before core.h by port/sloop.c (device) and host/ (PC).
 *
 *   fm1_in.notes      the keyboard: bit k = key k down (27 keys on the FM-1; ui/ sets the bits of the pads)
 *   fm1_in.buttons    the layer buttons held (seq.c ly_bit[]; ui/ sets them)
 *   fm1_irq_off/on    the UI's atomic sections against the render: here the render is the kernel's audio
 *                     task (priority 6), so a scheduler lock keeps it out (it never runs half-way when the UI
 *                     runs: a higher-priority task, one core)
 *   cpu1_*            one core: every unit renders here
 */
#ifndef SLOOP_PLAT_H
#define SLOOP_PLAT_H
#include <stdint.h>

#define FELUCCA_SLICE 0
#define FELUCCA_ARRANGER 1
#define FELUCCA_UAC 0
#define FELUCCA_CDC 0

/* hot code and data: the 5249 has no data cache and a 16-bit SDRAM bus (ARCHITECTURE.md of the drum machine) */
#if defined(__mcoldfire__)
#ifndef KSEC                          /* (k2.1) a section per object: --gc-sections drops the unused (board.h) */
#define KSEC_S2(x) #x
#define KSEC_S(x)  KSEC_S2(x)
#define KSEC(s)    s ".c" KSEC_S(__COUNTER__)
#endif
#define SL_HOT    __attribute__((section(".sram.text"), noinline))          /* SRAM0 code, -O2 (port/Makefile) */
uint32_t cpu_us(void);                                                       /* (kernel.h) */
#define SL_T()    cpu_us()
uint16_t sl_pt(void);                                                        /* (port/api.c: kernel.h prof_t) */
#define SL_PT()   sl_pt()
#define SL_S0     __attribute__((section(KSEC(".sram.data")), aligned(4)))         /* SRAM0 data (copied at boot) */
#define SL_S0R    __attribute__((section(KSEC(".sram.data.ro")), aligned(4)))      /* SRAM0, constant tables (copied at boot) */
#define SL_S1     __attribute__((section(KSEC(".sram1.bss")), aligned(4)))         /* SRAM1, NOLOAD: zeroed by sl_init */
#define SL_S1H    __attribute__((section(KSEC(".sram1hi.bss")), aligned(4)))       /* SRAM1 high, NOLOAD: zeroed by sl_init */
#define SL_S1M    __attribute__((section(KSEC(".sram1m.bss")), aligned(4)))        /* SRAM1 middle (4 KB), NOLOAD: zeroed by sl_init */
#define SL_HOT1   __attribute__((section(".sram1.text"), noinline))         /* SRAM1 top (12 KB) code, copied at boot */
#define SL_POOL                                                              /* (the FM-1's .pool: plain SDRAM here) */
#else
#define SL_HOT
#define SL_T()    0u
#define SL_PT()   0u
#define SL_S0
#define SL_S0R
#define SL_S1
#define SL_S1H
#define SL_S1M
#define SL_HOT1
#define SL_POOL
#endif

/* the kernel's ColdFire intrinsics (drum_machine/kernel/dsplib/cfint.h): 64-bit products without __muldi3, the
 * EMAC's Q31 product, ... (PORTING.md rule 12). The names the core uses: */
#include "cfint.h"
#define sl_umulsh cf_umulsh
#define sl_smulsh cf_smulsh
#define sl_usmulsh cf_usmulsh
#define sl_sge cf_sge

/* the per-sample loops on the EMAC (port/slk.h): the forms the boot check picked; the PC runs the models */
#include "slk.h"
#if defined(__mcoldfire__)
#define SLK slk
#else
#define SLK slk_models
#endif

static struct { volatile uint32_t notes, buttons; } fm1_in;
static volatile uint32_t fm1_remote_btn;

#if defined(__mcoldfire__)
extern volatile uint32_t rt_lock;       /* the kernel's (2.0, rtos.h): no task switch while it is set */
long rt_unlock_all(void);
static inline void fm1_irq_off(void) { rt_lock++; }
static inline void fm1_irq_on(void) { (void)rt_unlock_all(); }
#else
static inline void fm1_irq_off(void) {}
static inline void fm1_irq_on(void) {}
#endif
static inline void fm1_delay_ms(uint32_t ms) { (void)ms; }

/* the user sample slots USR1..USR4 (eng_sample.c smp_user_hdr_t images): loaded from the card into SDRAM
 * (ui/ samples), an empty header until then */
static const uint8_t *sl_user_img[4];
static const uint32_t sl_user_none[8];
#define SMP_USER_XIP(k) (sl_user_img[(k) & 3u] ? sl_user_img[(k) & 3u] : (const uint8_t *)sl_user_none)



/* (DP-008EX) the render's time per section, microseconds since boot (the CPU log of ui/app.c reads them: sl_prof):
 * a timer read at each boundary, ~10 a block of 32 samples */
enum { SLP_EV, SLP_P1, SLP_P2, SLP_P3, SLP_DR, SLP_TX, SLP_BUS, SLP_PFX, SLP_OUT, SLP_N };
static uint32_t sl_prof_us[SLP_N], slp_t;
#define SLP_START() (slp_t = SL_T())
#define SLP_MARK(k) do { uint32_t t_ = SL_T(); sl_prof_us[k] += t_ - slp_t; slp_t = t_; } while (0)

/* (DP-008EX) the engines' time on the chip (ui/cpulog.c "eng" / "phys"): t[] the profiling clock's ticks (kernel.h
 * prof_t: 16 core cycles) each engine took (render and its per-part block), n[] the voice-blocks it rendered;
 * ph[] PHYS by phase (ticks: the per-block coefficients, the per-sample model, the output loop) and its modes'
 * cache (eng_phys.c phys_render, phys_dsp.c px_modal_block).  To set against the bench's instructions
 * (tools/bench): cycles / instruction says what qemu's count misses (stalls, SDRAM code and data) */
enum { SLE_BLK, SLE_RUN, SLE_OUT, SLE_HIT, SLE_MISS, SLE_N };
typedef struct { uint32_t t[16], n[16], ph[SLE_N]; } sl_eprof_t;
static sl_eprof_t sl_ep SL_S0;
#define SLE_MARK(k, t0) do { uint16_t t_ = (uint16_t)SL_PT(); sl_ep.ph[k] += (uint16_t)(t_ - (t0)); (t0) = t_; } while (0)

#endif
