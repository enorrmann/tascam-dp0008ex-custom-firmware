# LOOPER (8 stereo loops recorded in bars, a metronome, the send effects on the DSP) on the DP-008EX: the drum machine's
# kernel (../drum_machine/kernel: audio, panel, LCD, SD, DSP effects, dsplib) + this application.
#
#   make            build/lp.bin (+ .elf, .map, size report)
#   make image      out/looper.101 = stock firmware + kboot + LOOPER
#   make host       PC tests of the engine and the disk scheduler (host/)
#   make bench      the engine on the emulated chip against the PC's, word for word (tools/bench)
#   make emu        the image on the emulated unit: takes recorded and played (tools/bench)
#   make clean
#   LOG=1           /CPU.LOG (the card's root), a line a second, and every cut in the sound as it happens (ui/cpulog.c)
#   LOG=1 SPY=1     and the sound of the first 30 s in /SNDnn.WAV (ui/spy.c), the input set up a part at a time
#   CHECK=1         the EMAC loops and the DMA checked again at boot (a mismatch stops the app)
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
B       ?= build
IMAGE   ?= out/looper.101
K       := $(DM)/kernel
FXD     := $(DM)/dsp/fx
PLC     := $(TOP)/padloop/core

INC := -I$(K)/include/libc -I$(K)/include -I$(K)/config -I$(K)/rtos \
       -I$(K)/third_party/fatfs -I$(K)/dsplib \
       -I$(FXD) -Icore -Iui -I$(PLC)

CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc -Wa,-I$(K)/dsplib \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
CFLAGS += -DRT_POOL=1                  # (k2.1) control blocks rt_create takes from rt_tpool (SRAM when room): the disk task
ASFLAGS := -mcpu=5249 $(INC) -Wa,-Icore -Wa,-I$(K)/dsplib -MMD -MP
# (k2.1) the C defines reach the assembly too: rt_cf.S's RT_STATS accounting (DM_RTSTATS / DM_TEST) was left out
ASDEFS = $(filter -D%,$(CFLAGS))
CFLAGS += -DAUDIO_CHUNK=128             # (k2.2) the kernel's render call a whole DMA block: core/lp.h LP_BLK
CFLAGS += -DAUDIO_BUF_SRAM1   # (k2.2) its 1 KB in SRAM1: SRAM0 for the engine's code and the kernel's vector table
CFLAGS += -DAUDIO_FULL_ONLY             # (k2.1) 44.1 kHz only: no half-rate path (1.7 KB of SRAM)

CFLAGS += -DMFX_INST=8                  # an insert a track: PADLOOP's effects (core/insfx.c, padloop/core/mfx_wire.h)
CFLAGS += -DAUDIO_INPUT_SRAM1           # the input always runs: its block in SRAM1 (kernel audio.c input_drain)

ifneq ($(LOG),1)
CFLAGS += -DDM_NOLOG
else
# Not with CHECK=1: the DSP runtime does not fit its 8 KB with both FX_STATS and FX_BOOTCHECK.
CFLAGS += -DLP_CPULOG -DDM_RTSTATS -DDM_FXSTATS
ifeq ($(SPY),1)
CFLAGS += -DAUDIO_SPY
endif
DSPFX_DEF += -DFX_STATS
CHECK :=
endif
ifeq ($(CHECK),1)
CFLAGS += -DDM_BOOTCHECK
DSPFX_DEF += -DFX_BOOTCHECK
endif

# ---- kernel (shared with the drum machine) ----
KERNEL_C := main.c cpu.c log.c printf.c libc.c dmacopy.c panic.c qspi.c lcd.c gfx.c panel.c \
            sd.c sdhost.c usb.c fs.c mempool.c audio.c dsp.c dspfx.c uikit.c sys.c \
            dsplib_init.c kfile.c ctl.c fxui.c mixspan_sel.c prefetch.c seditui.c
# (k2.1) the samplers' pieces are the kernel's: the voice loops (mixspan, EMAC, checked on the chip) and their C check,
# the import's sinc kernel (rstab.c), the voices' DMA prefetch (src/prefetch.c)
DSPLIB_C := fltemac.c flttab.c dsptab.c dsputil.c mixspan_check.c rstab.c rsdot.c sedit.c
KSRC_C := $(addprefix $(K)/src/,$(KERNEL_C)) $(K)/rtos/rt.c $(K)/rtos/heap.c \
          $(K)/third_party/fatfs/ff.c $(K)/third_party/fatfs/ffunicode.c \
          $(addprefix $(K)/dsplib/,$(DSPLIB_C))
KSRC_S := $(K)/src/start.S $(K)/rtos/rt_cf.S $(K)/src/dsp_blobs.S $(K)/dsplib/fltemac_cf.S $(K)/dsplib/mixspan_cf.S

# ---- application ----
# core/engine.c, core/store.c: -Os, their per-block / per-sample functions at -O2 (LP_HOT: in SRAM; LP_COOL: the SDRAM,
# through the I-cache: core/lpsec.h)
APP_C := core/engine.c core/store.c core/song.c core/sample.c core/tune.c core/insfx.c core/insoff.c ui/app.c ui/boot.c ui/disk.c ui/sfile.c ui/cpulog.c ui/spy.c ui/import.c ui/browse.c ui/wave.c

KOBJ := $(patsubst $(K)/%.c,$(B)/k/%.o,$(KSRC_C)) $(patsubst $(K)/%.S,$(B)/k/%.o,$(KSRC_S))
AOBJ := $(patsubst %.c,$(B)/%.o,$(APP_C)) $(B)/pl/mfx.o
# the kernel's filters (flt_svf_emac, per sample) in SRAM0: their object's .text renamed
KOBJ := $(subst $(B)/k/dsplib/fltemac_cf.o,$(B)/k/dsplib/fltemac_cf_sram.o,$(KOBJ))
OBJ  := $(KOBJ) $(AOBJ)
all: $(B)/lp.bin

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
$(B)/core/engine.o $(B)/core/store.o $(B)/core/insfx.o $(B)/core/insoff.o $(B)/ui/disk.o: CFLAGS += -fno-tree-loop-distribute-patterns
$(B)/k/src/sdhost.o: CFLAGS += -O2

$(B)/k/%.o: $(K)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/k/%.o: $(K)/%.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

$(B)/pl/%.o: $(PLC)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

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
$(B)/lp.elf: $(OBJ) $(K)/kernel.ld $(K)/tools/rtsram.py
	python3 $(K)/tools/rtsram.py $(OBJCOPY) -- $(LD) -T $(K)/kernel.ld --gc-sections -nostdlib -Map $(B)/lp.map -o $@ $(OBJ)
	$(SIZE) $@
	@python3 tools/sramsize.py $@

$(B)/lp.bin: $(B)/lp.elf
	$(OBJCOPY) -O binary $< $@
	@python3 $(K)/tools/kcheck.py $< $@

# kboot (dual boot loader) built from a copy (kboot/: the payload LZ4-compressed, in the app extension)
image: $(B)/lp.bin
	@mkdir -p out $(B)/kboot
	cp kboot/kboot.S kboot/patch.toml kboot/unlz.c $(K)/kboot/keyscan.c $(B)/kboot/
	python3 tools/mkpayload_lz.py $(B)/lp.bin $(B)/kboot/payload.inc
	$(FW) build $(B)/kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)

# the same kernel + application as a program for the launcher (../launcher): a file for the card's /APPS
app: $(B)/lp.bin
	python3 $(K)/tools/mkapp.py $< out/looper.dpa

host:
	$(MAKE) -C host run

bench:
	tools/bench/engine_check.sh

emu: image
	python3 tools/bench/emu_rec.py --img $(IMAGE) --elf $(B)/lp.elf --keep $(B)/emu

clean:
	rm -rf build
	$(MAKE) -C host clean

.PHONY: all image app host bench emu clean

-include $(OBJ:.o=.d)
