# PADLOOP (a pad sampler / looper after the SP-404's sample mode, patterns, looper, skip-back and bus effects; no DJ
# mode) on the DP-008EX: the drum machine's kernel (../drum_machine/kernel: audio, panel, LCD, SD, DSP effects,
# dsplib) + this application.
#
#   make            build/pl.bin (+ .elf, .map, size report)
#   make image      out/padloop.101 (SR=22050: out/padloop22.101) = stock firmware + kboot + PADLOOP
#   make host       PC tests of the engine (host/: golden renders, the sequencer, the sample tools, the WAV import,
#                   the streamed voices against the same ones in memory, the takes' ring)
#   make bench      the voice loops (reverse included) against their C model on the emulated chip (tools/bench)
#   make clean
#   SR=44100        the engine's rate (default, as the drum machine: the whole band); SR=22050: half the CPU per
#                   voice and twice the seconds of memory, samples cut at ~10 kHz (core/plrate.h).  Each rate builds
#                   in its own folder (build/, build22/) into its own image (out/padloop.101, out/padloop22.101)
#   LOG=1           /CPU.LOG (the card's root), a line a second (ui/cpulog.c)
#   CHECK=1         the EMAC loops checked again at boot (a mismatch stops the app)
#   LTO=1           (k2.1, test) the C compiled as one program (-flto, one partition, whole program) before the link:
#                   calls between files inlined or short (one .sram.text a bank), what nothing calls dropped; in
#                   build_lto/ (build_lto22/), into out/padloop_lto.101
#
# Needs: binutils-m68k-linux-gnu gcc-m68k-linux-gnu python3 (fwkit).

CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
LD      := $(CROSS)ld
OBJCOPY := $(CROSS)objcopy
SIZE    := $(CROSS)size
GCCINC  := $(shell $(CC) -print-file-name=include)

TOP     := ..
DM      := $(TOP)/drum_machine
FW      := python3 $(TOP)/fwkit/fw.py
SR      ?= 44100
ifeq ($(LTO),1)
LTOSFX  := _lto
endif
ifeq ($(SR),44100)
B       ?= build$(LTOSFX)
IMAGE   ?= out/padloop$(LTOSFX).101
else ifeq ($(SR),22050)
B       ?= build$(LTOSFX)22
IMAGE   ?= out/padloop$(LTOSFX)22.101
else
$(error SR: 44100 or 22050)
endif
K       := $(DM)/kernel
FXD     := $(DM)/dsp/fx

INC := -I$(K)/include/libc -I$(K)/include -I$(K)/config -I$(K)/rtos \
       -I$(K)/third_party/fatfs -I$(K)/dsplib \
       -I$(FXD) -Icore -Iui

CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc -Wa,-I$(K)/dsplib \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
CFLAGS += -DRT_POOL=1                  # (k2.1) control blocks rt_create takes from rt_tpool (SRAM when room): disk (import, on demand, on the heap)
ASFLAGS := -mcpu=5249 $(INC) -Wa,-Icore -Wa,-I$(K)/dsplib -MMD -MP
# (k2.1) the C defines reach the assembly too: rt_cf.S's RT_STATS accounting (DM_RTSTATS / DM_TEST) was left out
ASDEFS = $(filter -D%,$(CFLAGS))
CFLAGS += -DPL_SR_HZ=$(SR)
CFLAGS += -DAUDIO_CHUNK=128             # (k2.2) the kernel's render call a whole DMA block: core/plrate.h PL_BLK
CFLAGS += -DAUDIO_BUF_SRAM1   # (k2.2) its 1 KB in SRAM1: SRAM0 for the engine's code and the kernel's vector table
ifeq ($(SR),22050)
CFLAGS += -DAUDIO_HALF_ONLY             # kernel 1.56 (PORTING rule 19): 22.05 kHz only, the full-rate path stays in the SDRAM
else
CFLAGS += -DAUDIO_FULL_ONLY             # (k2.1) 44.1 kHz only: no half-rate path (1.7 KB of SRAM)
endif

ifneq ($(LOG),1)
CFLAGS += -DDM_NOLOG
else
# Not with CHECK=1: the DSP runtime does not fit its 8 KB with both FX_STATS and FX_BOOTCHECK.
CFLAGS += -DPL_CPULOG -DDM_RTSTATS -DDM_FXSTATS
DSPFX_DEF += -DFX_STATS
CHECK :=
endif
ifeq ($(LTO),1)
CFLAGS += -flto -flto-partition=one -fno-fat-lto-objects
endif
ifeq ($(CHECK),1)
CFLAGS += -DDM_BOOTCHECK
DSPFX_DEF += -DFX_BOOTCHECK
endif

# ---- kernel (shared with the drum machine) ----
KERNEL_C := main.c cpu.c log.c printf.c libc.c dmacopy.c panic.c qspi.c lcd.c gfx.c panel.c \
            sd.c sdhost.c usb.c fs.c mempool.c audio.c dsp.c dspfx.c uikit.c sys.c \
            dsplib_init.c kfile.c ctl.c fxui.c mixspan_sel.c prefetch.c
# (k2.1) the samplers' pieces are the kernel's: the voice loops (mixspan, EMAC, checked on the chip) and their C check,
# the import's sinc kernel (rstab.c), the voices' DMA prefetch (src/prefetch.c)
DSPLIB_C := fltemac.c flttab.c dsptab.c dsputil.c mixspan_check.c rstab.c rsdot.c
KSRC_C := $(addprefix $(K)/src/,$(KERNEL_C)) $(K)/rtos/rt.c $(K)/rtos/heap.c \
          $(K)/third_party/fatfs/ff.c $(K)/third_party/fatfs/ffunicode.c \
          $(addprefix $(K)/dsplib/,$(DSPLIB_C))
KSRC_S := $(K)/src/start.S $(K)/rtos/rt_cf.S $(K)/src/dsp_blobs.S $(K)/dsplib/fltemac_cf.S $(K)/dsplib/mixspan_cf.S

# ---- application ----
# core/engine.c, core/mfxcf.c: -Os, their per-block / per-sample functions at -O2 (PL_HOT*: in SRAM; PL_COOL: the
# SDRAM, through the I-cache: core/plsec.h)
APP_C := core/engine.c core/strm.c core/mfxcf.c core/mfx.c core/seq.c core/smp.c core/plcheck.c \
         core/bpmdet.c ui/app.c ui/ptn.c ui/smpedit.c ui/efx.c ui/keymap_dp008.c ui/proj.c ui/wav.c ui/sfile.c \
         ui/wout.c ui/disk.c ui/bgimp.c ui/prefetch.c ui/browse.c ui/cpulog.c ui/mixsel.c

KOBJ := $(patsubst $(K)/%.c,$(B)/k/%.o,$(KSRC_C)) $(patsubst $(K)/%.S,$(B)/k/%.o,$(KSRC_S))
AOBJ := $(patsubst %.c,$(B)/%.o,$(APP_C))
# the kernel's filters (flt_svf_emac, per sample) in SRAM0: their object's .text renamed
KOBJ := $(subst $(B)/k/dsplib/fltemac_cf.o,$(B)/k/dsplib/fltemac_cf_sram.o,$(KOBJ))
OBJ  := $(KOBJ) $(AOBJ)
# the assembly's objects (never LTO) and the C's
SOBJ := $(filter $(patsubst $(K)/%.S,$(B)/k/%.o,$(KSRC_S)) $(B)/k/dsplib/fltemac_cf_sram.o,$(OBJ))
COBJ := $(filter-out $(SOBJ),$(OBJ))
ifeq ($(LTO),1)
# (k2.1) LTO=1: a whole-program link first (the plugin sees what the assembly calls: the rest of the C can be inlined
# and dropped), its LTRANS assembly kept and assembled into lto.o (real code), then the link as always (rtsram.py, kcheck).  (-r would
# keep every global function: +668 B, measured.)
LOBJ := $(B)/lto.o $(SOBJ)
$(B)/lto.o: $(COBJ) $(SOBJ) $(K)/kernel.ld
	@rm -rf $(B)/wp && mkdir -p $(B)/wp
	$(CC) $(filter-out -MMD -MP,$(CFLAGS)) -nostdlib -T $(K)/kernel.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments \
	    -save-temps=obj -o $(B)/wp/full.elf $(COBJ) $(SOBJ)
	$(CC) $(filter-out -MMD -MP -flto%,$(CFLAGS)) -c $(B)/wp/full.elf.ltrans0.ltrans.s -o $@   # (save-temps keeps the .s)
else
LOBJ := $(OBJ)
endif

all: $(B)/pl.bin

# the objects follow the build's flags: LOG=1 after a release build (or CHECK=1) rebuilds them all, not only what
# changed (a mixed image: 2026-12-18)
FSTAMP := $(B)/flags.txt
FLAGS_NOW := $(CFLAGS) | $(ASFLAGS) | $(DSPFX_DEF)
ifneq ($(file < $(FSTAMP)),$(FLAGS_NOW))
$(shell mkdir -p $(B))
$(file > $(FSTAMP),$(FLAGS_NOW))
endif
$(OBJ) $(B)/k/dsplib/fltemac_cf.o $(B)/dsp/dsp_fxrt.bin: $(FSTAMP)

$(B)/k/third_party/%.o: CFLAGS += -w
# the engine's loops stay loops (not memset / memcpy calls into the SDRAM)
$(B)/core/engine.o $(B)/core/mfxcf.o $(B)/core/strm.o: CFLAGS += -fno-tree-loop-distribute-patterns
$(B)/k/src/sdhost.o: CFLAGS += -O2

$(B)/k/%.o: $(K)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/k/%.o: $(K)/%.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

$(B)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/k/dsplib/fltemac_cf_sram.o: $(B)/k/dsplib/fltemac_cf.o
	$(OBJCOPY) --rename-section .text=.sram.text $< $@

# DSP blobs: the kernel's prebuilt ones (kernel/blobs: reverb, delay, ...) + the effects runtime, built here
DSPP_CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdlib -fno-pic \
               -fomit-frame-pointer -fno-asynchronous-unwind-tables -Wall -Wextra
DSPFX_CFLAGS := $(DSPP_CFLAGS) -O2 -I$(FXD) -I$(K)/dsplib -Icore -fno-tree-loop-distribute-patterns -fno-common
$(B)/dsp/dsp_fxrt.bin: $(FXD)/rt_start.S $(FXD)/rt.c $(FXD)/rt.ld $(FXD)/fxapi.h
	@mkdir -p $(B)/dsp
	$(CC) $(DSPFX_CFLAGS) -c $(FXD)/rt_start.S -o $(B)/dsp/fxrt_start.o
	$(CC) $(DSPFX_CFLAGS) $(DSPFX_DEF) -c $(FXD)/rt.c -o $(B)/dsp/fxrt.o
	$(LD) -T $(FXD)/rt.ld -o $(B)/dsp/fxrt.elf $(B)/dsp/fxrt_start.o $(B)/dsp/fxrt.o
	$(OBJCOPY) -O binary $(B)/dsp/fxrt.elf $@

$(B)/k/src/dsp_blobs.o: $(K)/src/dsp_blobs.S $(B)/dsp/dsp_fxrt.bin $(wildcard $(K)/blobs/*.bin)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -Wa,-I$(DM) -c $< -o $@

# (kernel 1.61) the link through the kernel's tools/rtsram.py: the scheduler into the SRAM left free
$(B)/pl.elf: $(LOBJ) $(K)/kernel.ld $(K)/tools/rtsram.py
	python3 $(K)/tools/rtsram.py $(OBJCOPY) -- $(LD) -T $(K)/kernel.ld --gc-sections -nostdlib -Map $(B)/pl.map -o $@ $(LOBJ)
	$(SIZE) $@
	@python3 tools/sramsize.py $@

$(B)/pl.bin: $(B)/pl.elf
	$(OBJCOPY) -O binary $< $@
	@python3 $(K)/tools/kcheck.py $< $@

# kboot (dual boot loader) built from a copy (kboot/: the payload LZ4-compressed, in the app extension)
image: $(B)/pl.bin
	@mkdir -p out $(B)/kboot
	cp kboot/kboot.S kboot/patch.toml kboot/unlz.c $(K)/kboot/keyscan.c $(B)/kboot/
	python3 tools/mkpayload_lz.py $(B)/pl.bin $(B)/kboot/payload.inc
	$(FW) build $(B)/kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)

# the same kernel + application as a program for the launcher (../launcher): a file for the card's /APPS
APP ?= $(basename $(notdir $(IMAGE)))
app: $(B)/pl.bin
	python3 $(K)/tools/mkapp.py $< out/$(APP).dpa

host:
	$(MAKE) -C host -B run SR=44100
	$(MAKE) -C host -B run SR=22050

bench:
	tools/bench/span_check.sh

clean:
	rm -rf build build22 build_lto build_lto22
	$(MAKE) -C host clean

.PHONY: all image app host bench clean

-include $(OBJ:.o=.d)
