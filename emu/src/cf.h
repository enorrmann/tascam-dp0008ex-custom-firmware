/* SPDX-License-Identifier: MIT
 * emu: a cycle-timed model of the MCF5249 (ColdFire V2 core, ISA_A + hardware divide + EMAC) for the DP-008EX.
 * README.md says what is exact and what is modelled. */
#ifndef CF_H
#define CF_H
#include <stdint.h>
#include <stdio.h>

/* ---- timing parameters, tenths of a core cycle (140 MHz). Defaults: the MCF5249 UM tables (§3.6-3.10) for the
 * instructions, the chip's boot probe (CPU.LOG "cyc/10", drum_machine/kernel/dsplib/cftime.h) for what the tables
 * do not give, and emu/tools/calibrate for the rest (README.md). All can be set from the command line (-T name=v). */
typedef struct {
    int sdram_rd_l;      /* extra for a long read from the SDRAM (no data cache; 16-bit bus): drd 25.6 - 2 */
    int sdram_rd_w;      /* a byte / word read */
    int sdram_wr;        /* the SDRAM busy after a write (CACR DBWE = 1: the write is buffered, the core goes on) */
    int sdram_burst;     /* each next longword of a movem.l read from the SDRAM (a burst: chip movem_sdram 36.3 / 4) */
    int sdram_wr_burst;  /* the same for a movem.l store on a line the movem covers whole (chip movem_sdram_wr 30.2, 72.6 across) */
    int ic_hit;          /* an I-cache hit, a longword (chip: 4-byte instructions 1.5 a piece, 6-byte 2) */
    int io_rd, io_wr;    /* MBAR / MBAR2 peripherals */
    int flash_rd;        /* the boot flash */
    int ic_miss;         /* an I-cache miss: the critical longword from the SDRAM (UM §5.3.5) */
    int ic_burst;        /* each next longword of the line fill (the fill buffer) */
    int ic_flash_miss;   /* a miss to the flash */
    int ib;              /* the instruction buffer, longwords the IFP may fetch ahead (UM §3.1) */
    int kbus;            /* the IFP and the operand accesses share the core's local bus: 1 = modelled */
    int emac_lat;        /* a MAC's result readable this many cycles after the MAC issued (mac + movclr = 5.2) */
    int div_l;           /* divu.l / divs.l / remu.l / rems.l, register operand (chip: 37.0) */
    int div_w;
    int mul_l;           /* muls.l / mulu.l (chip: 4.2) */
    int mul_w;
    int store_stall;     /* a store right after a store waits up to this (UM §3.6.1: 2 cycles) */
    int ic_on;           /* the I-cache modelled (else every SDRAM fetch hits) */
    int ifp;             /* the fetch pipeline modelled (else the UM's assumption: the OEP never waits) */
} cf_timing_t;
extern cf_timing_t cf_t;
int cf_timing_set(const char *nv);   /* "name=value" (tenths); 0 = unknown name */
void cf_timing_print(FILE *f);

/* ---- the memory map (big endian) */
#define SDRAM_SIZE (8u << 20)
#define SRAM0_BASE 0xA0000000u
#define SRAM0_SIZE 0x8000u
#define SRAM1_BASE 0xA0010000u
#define SRAM1_SIZE 0x10000u
#define FLASH_BASE 0xFFE00000u
#define FLASH_SIZE (2u << 20)
#define MBAR_BASE  0x40000000u
#define MBAR2_BASE 0x80000000u
extern int cf_dsp_mem;                           /* 1: the effects DSP (dspbench): 0x700000..0x71FFFF is SRAM */
extern uint8_t mem_sdram[SDRAM_SIZE], mem_sram0[SRAM0_SIZE], mem_sram1[SRAM1_SIZE], mem_flash[FLASH_SIZE];

/* peripherals: the system model (sys.c) answers MBAR / MBAR2; size 1, 2 or 4 */
typedef uint32_t (*io_rd_fn)(uint32_t a, int size);
typedef void (*io_wr_fn)(uint32_t a, uint32_t v, int size);
extern io_rd_fn cf_io_rd;
extern io_wr_fn cf_io_wr;

/* ---- the CPU */
typedef struct {
    uint32_t d[8], a[8];         /* a[7]: the active stack pointer */
    uint32_t pc, sr;
    uint32_t other_sp;           /* the inactive one (USP in supervisor mode, SSP in user mode) */
    uint32_t vbr, cacr, rambar0, rambar1, mbar, mbar2;
    int64_t acc[4];              /* EMAC accumulators, 48 bits, sign-extended */
    uint32_t macsr, mask;
    uint64_t t;                  /* time, tenths of a cycle */
    uint64_t acc_ready[4];       /* when each accumulator's last MAC result is readable */
    uint64_t store_free;         /* the store resources free again (consecutive stores) */
    uint64_t insns;
    uint32_t stopped;            /* STOP: waiting for an interrupt */
    uint32_t halted;             /* a fault we cannot take, or the harness' return address reached */
    uint32_t ipl_pending;        /* the highest interrupt level asserted (sys.c) */
    uint32_t ipl_vector;         /* its vector (autovector when 0) */
    uint32_t emac_bad;           /* MACSR modes the model does not cover (saturation, rounding, unsigned) */
    uint32_t fault_pc, fault_op;
} cf_cpu_t;
extern cf_cpu_t cpu;
extern uint32_t cf_emac_sf_unmeasured;            /* EMAC scale factors run that the chip has not confirmed */

/* the I-cache: direct mapped, 512 lines of 16 bytes (MCF5249 UM §5.2) */
typedef struct { uint32_t tag[512]; uint8_t valid[512]; uint64_t hits, misses, fetch_stall, sram_lw, sdram_lw; } icache_t;
extern icache_t ic;
void ic_invalidate(void);
extern int cf_cacr_ic;                           /* 1: the I-cache on only with CACR CENB (full system) */

uint32_t mem_rd(uint32_t a, int size);           /* timed (the data penalties) */
void mem_wr(uint32_t a, uint32_t v, int size);
uint32_t mem_peek(uint32_t a, int size);         /* untimed, no side effects (the harness, the loaders) */
void mem_poke(uint32_t a, uint32_t v, int size);
uint8_t *mem_ptr(uint32_t a, uint32_t n);        /* host pointer to n bytes of RAM / flash, 0 if not RAM */

void cf_reset(uint32_t pc, uint32_t sp);
int cf_step(void);                               /* one instruction (or an interrupt taken); 0 = halted */
void cf_exception(uint32_t vector, uint32_t pc);  /* take vector (the frame, VBR) */
extern void (*cf_exc_hook)(uint32_t vector, uint32_t pc, uint32_t sr);   /* after each exception taken */

/* misaligned operands (dp8 EMU_MISALIGN): pc, address, size, write, 0 SDRAM / 1 SRAM, the extra time (tenths);
 * size 16 + n: an SDRAM movem.l of n >= 4 longs, the extra time its line bursts lost (cf_movem_lost) */
typedef void (*mis_fn)(uint32_t pc, uint32_t a, int size, int wr, int sram, uint32_t pen);
extern mis_fn cf_mis;
extern uint64_t cf_dacc[2][2];
/* every data access to the SDRAM (not instruction fetches): the instruction's pc, the address, size, write, and the
 * cycles it cost the core (reads: the wait and the access; writes: the wait). slbench -D */
typedef void (*sdram_fn)(uint32_t pc, uint32_t a, int s, int wr, uint32_t cyc);
extern sdram_fn cf_sdram_hook;
extern uint32_t cf_ifstall;   /* the instruction just run: the cycles (tenths) it waited for its fetch (cf_prof reads it) */
uint32_t cf_movem_lost(uint32_t a, uint32_t cnt);

/* profiling: called with the PC and the time each instruction took (tenths) */
typedef void (*prof_fn)(uint32_t pc, uint32_t dt);
extern prof_fn cf_prof;
/* a hook when the PC reaches an address (the harness' return address): returns 1 to stop */
extern uint32_t cf_stop_pc;
extern uint32_t cf_watch;                        /* debug: report writes to this word */
#endif
