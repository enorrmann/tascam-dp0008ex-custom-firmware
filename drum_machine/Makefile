# DP-008EX drum machine: kernel (kernel/) + application (app/) in one image.
#
#   make            build/dm.bin (+ .elf, .map, size report)
#   make image      out/drum.101 = stock firmware + kboot + drum machine
#   make host       PC build of the core + tests (host/), writes host/out/demo.wav
#   make clean
#
# Needs: binutils-m68k-linux-gnu gcc-m68k-linux-gnu python3 (fwkit).

CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
LD      := $(CROSS)ld
OBJCOPY := $(CROSS)objcopy
SIZE    := $(CROSS)size
GCCINC  := $(shell $(CC) -print-file-name=include)

TOP     := ..
TRK     := $(TOP)/tracker
FW      := python3 $(TOP)/fwkit/fw.py
B       := build
K       := kernel

INC := -I$(K)/include/libc -I$(K)/include -I$(K)/config -I$(K)/rtos \
       -I$(K)/third_party/fatfs -I$(K)/dsplib \
       -Iapp/core -Iapp/ui -I$(TRK) -Idsp/fx

CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc -Wa,-I$(K)/dsplib \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
CFLAGS += -DRT_POOL=2                  # (k2.1) control blocks rt_create takes from rt_tpool (SRAM when room): bgcopy, sstream (the LOG build's cpulog on the heap)
CFLAGS += -DAUDIO_FULL_ONLY             # (k2.1) 44.1 kHz only: no half-rate path in the kernel (1.7 KB of SRAM)
ASFLAGS := -mcpu=5249 $(INC) -MMD -MP
# (k2.1) the C defines reach the assembly too: rt_cf.S's RT_STATS accounting (DM_RTSTATS / DM_TEST) was left out
ASDEFS = $(filter -D%,$(CFLAGS))

# Release build by default (1.49): no logging (no klog lines, no
# /KERNEL.LOG, /AUDIO.LOG or /CPU.LOG, no "Log" in the system menu, no
# render timing in the audio path).  make LOG=1 ... = with logging.
# After switching run "make clean" (objects do not track the flag).
ifeq ($(LOG),1)
NOLOG := 0
else
NOLOG := 1
endif
ifeq ($(NOLOG),1)
CFLAGS += -DDM_NOLOG
endif
# make CHECK=1 ...: the boot checks of the EMAC loops and the prefetch (kernel.h BOOTCHECK): after a change to a
# loop or to the compiler flags, once on the unit; a mismatch stops the app.  "make clean" after switching.
ifeq ($(CHECK),1)
CFLAGS += -DDM_BOOTCHECK
DSPFX_DEF += -DFX_BOOTCHECK
endif
# make TEST=1 ...: test build: the test screens in the system menu (audio
# test, SD tests, pots, keys, DMA / DSP probes), the measurements (CPU
# log, render / SD / stream timing, FreeRTOS run-time stats, the DSP's
# load reports, Status screen figures) and the boot checks / benches.
# Not in a normal build.  After switching run "make clean".
ifeq ($(TEST),1)
CFLAGS += -DDM_TEST -DDM_BOOTCHECK
DSPFX_DEF += -DFX_STATS -DFX_BOOTCHECK
endif

# ---- kernel: drivers, RTOS, file system, system services ----
KERNEL_C := main.c cpu.c log.c printf.c libc.c dmacopy.c panic.c qspi.c lcd.c gfx.c panel.c \
            sd.c sdhost.c usb.c fs.c mempool.c audio.c dsp.c dspfx.c uikit.c sys.c \
            dsplib_init.c kfile.c ctl.c fxui.c mixspan_sel.c prefetch.c
# kernel DSP library (kernel/dsplib, portable: the host tests build it too); (k2.1) the samplers' voice loops
# (mixspan) and the import's sinc kernel (rstab.c) are the kernel's, PADLOOP's too
DSPLIB_C := fltemac.c flttab.c dsptab.c dsputil.c mixspan_check.c rstab.c rsdot.c
ifeq ($(TEST),1)
KERNEL_C += dspprobe.c
endif
SRC_C := $(addprefix $(K)/src/,$(KERNEL_C)) \
         $(K)/rtos/rt.c $(K)/rtos/heap.c \
         $(K)/third_party/fatfs/ff.c $(K)/third_party/fatfs/ffunicode.c \
         $(addprefix $(K)/dsplib/,$(DSPLIB_C))
SRC_S := $(K)/src/start.S $(K)/rtos/rt_cf.S $(K)/src/dsp_blobs.S $(K)/dsplib/fltemac_cf.S $(K)/dsplib/mixspan_cf.S

# ---- application: portable core + device UI ----
SRC_C += app/core/util.c app/core/wav.c app/core/smplib.c app/core/sstream.c app/core/wavconv.c app/core/engine.c app/core/wavetable.c app/core/freeze.c app/core/wttab.c \
         app/core/ini.c app/core/files.c app/core/patfile.c app/core/midifile.c app/core/tables.c \
         app/ui/io_fatfs.c app/ui/app.c app/ui/screens.c app/ui/scr_tracker.c app/ui/scr_project.c app/ui/bgcopy.c app/ui/prefetch.c app/ui/strmtask.c app/ui/scr_sample.c app/ui/scr_fx.c app/ui/cpulog.c

# tracker library (shared, lives outside this project)
TRK_C := tracker.c trk_play.c trk_phrase.c trk_chords.c

OBJ := $(patsubst %.c,$(B)/%.o,$(SRC_C)) $(patsubst %.S,$(B)/%.o,$(SRC_S)) \
       $(addprefix $(B)/tracker/,$(TRK_C:.c=.o))

$(B)/tracker/%.o: $(TRK)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/$(K)/third_party/%.o: CFLAGS += -w
# SD driver at -O2: with -Os the per-word loops reloaded their arguments
# from the task stack in SDRAM (1.01: reads 3.3-5.1 MB/s at -O2 vs 2.1-2.9)
$(B)/$(K)/src/sdhost.o: CFLAGS += -O2
# stream conversion loops (sstream.c conv, in SRAM): registers, not stack reloads
$(B)/app/core/sstream.o: CFLAGS += -O2
$(B)/app/core/wavconv.o: CFLAGS += -O2
$(B)/app/core/wavetable.o: CFLAGS += -O2

all: $(B)/dm.bin

# the objects follow the build's flags: a release after LOG=1 (or CHECK=1) rebuilds them all, no mixed image
FSTAMP := $(B)/flags.txt
FLAGS_NOW := $(CFLAGS) | $(ASFLAGS) | $(DSPFX_DEF)
ifneq ($(file < $(FSTAMP)),$(FLAGS_NOW))
$(shell mkdir -p $(B))
$(file > $(FSTAMP),$(FLAGS_NOW))
endif
$(OBJ) $(B)/dsp/dsp_fxrt.bin: $(FSTAMP)

$(B)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

# own DSP program: loaded by the DSP's resident loader at DSP 0x708ac0
$(K)/blobs/dsp_own.bin: dsp/dsp_own.S
	@mkdir -p $(B)/dsp
	$(CROSS)as -mcpu=5249 -o $(B)/dsp/dsp_own.o $<
	$(LD) -Ttext=0x708ac0 -e 0x708c38 -o $(B)/dsp/dsp_own.elf $(B)/dsp/dsp_own.o
	$(OBJCOPY) -O binary $(B)/dsp/dsp_own.elf $@
	@test $$(stat -c %s $@) -eq 8408 || (echo "dsp_own.bin must be 0x20d8 bytes"; false)

# DSP probe (kernel 1.07): sent by the second-stage loader of dsp_own to DSP 0x70B000
DSPP_CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdlib -fno-pic \
               -fomit-frame-pointer -fno-asynchronous-unwind-tables -Wall -Wextra
$(K)/blobs/dsp_probe.bin: dsp/probe/start.S dsp/probe/probe.c dsp/probe/probe.ld
	@mkdir -p $(B)/dsp
	$(CC) $(DSPP_CFLAGS) -c dsp/probe/start.S -o $(B)/dsp/probe_start.o
	$(CC) $(DSPP_CFLAGS) -c dsp/probe/probe.c -o $(B)/dsp/probe.o
	$(LD) -T dsp/probe/probe.ld -o $(B)/dsp/probe.elf $(B)/dsp/probe_start.o $(B)/dsp/probe.o
	$(OBJCOPY) -O binary $(B)/dsp/probe.elf $@

# DSP effects (kernel 1.44): runtime (sent to dsp_own's loader, DSP 0x70B000)
# and effect modules (linked at FX_SLOT, sent to the runtime), all C
DSPFX_CFLAGS := $(DSPP_CFLAGS) -O2 -Idsp/fx -I$(K)/dsplib -fno-tree-loop-distribute-patterns -fno-common
# the runtime goes to build/ (not kernel/blobs): it differs between test and
# normal builds (FX_STATS: load measurement and status reports)
$(B)/dsp/dsp_fxrt.bin: dsp/fx/rt_start.S dsp/fx/rt.c dsp/fx/rt.ld dsp/fx/fxapi.h
	@mkdir -p $(B)/dsp
	$(CC) $(DSPFX_CFLAGS) -c dsp/fx/rt_start.S -o $(B)/dsp/fxrt_start.o
	$(CC) $(DSPFX_CFLAGS) $(DSPFX_DEF) -c dsp/fx/rt.c -o $(B)/dsp/fxrt.o
	$(LD) -T dsp/fx/rt.ld -o $(B)/dsp/fxrt.elf $(B)/dsp/fxrt_start.o $(B)/dsp/fxrt.o
	$(OBJCOPY) -O binary $(B)/dsp/fxrt.elf $@
$(K)/blobs/fx_%.bin: dsp/fx/%.c dsp/fx/mod.ld dsp/fx/fxapi.h dsp/fx/fxlib.h dsp/fx/rev_core.h dsp/fx/dly_core.h dsp/fx/ps.h
	@mkdir -p $(B)/dsp
	$(CC) $(DSPFX_CFLAGS) -c $< -o $(B)/dsp/fx_$*.o
	$(LD) -T dsp/fx/mod.ld -o $(B)/dsp/fx_$*.elf $(B)/dsp/fx_$*.o
	$(OBJCOPY) -O binary -j .text $(B)/dsp/fx_$*.elf $@
	@! $(CROSS)objdump -d $(B)/dsp/fx_$*.elf | grep -E '\s(div|rem)[su]' || (echo "divide in DSP module"; false)

$(B)/$(K)/src/dsp_blobs.o: $(K)/blobs/dsp_own.bin $(K)/blobs/dsp_probe.bin $(B)/dsp/dsp_fxrt.bin \
                           $(K)/blobs/fx_reverb.bin $(K)/blobs/fx_delay.bin $(K)/blobs/fx_revdly.bin \
                           $(K)/blobs/fx_granular.bin $(K)/blobs/fx_resonator.bin $(K)/blobs/fx_tapestop.bin

# (kernel 1.61) the link through the kernel's tools/rtsram.py: the scheduler into the SRAM left free
$(B)/dm.elf: $(OBJ) $(K)/kernel.ld $(K)/tools/rtsram.py
	python3 $(K)/tools/rtsram.py $(OBJCOPY) -- $(LD) -T $(K)/kernel.ld --gc-sections -nostdlib -Map $(B)/dm.map -o $@ $(OBJ)
	$(SIZE) $@

$(B)/dm.bin: $(B)/dm.elf
	$(OBJCOPY) -O binary $< $@
	@python3 $(K)/tools/kcheck.py $< $@

IMAGE := out/drum.101

image: $(B)/dm.bin
	@mkdir -p out
	python3 $(K)/tools/mkpayload.py $(B)/dm.bin $(K)/kboot/payload.inc
	$(FW) build $(K)/kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)

# the same kernel + application as a program for the launcher (../launcher): a file for the card's /APPS
app: $(B)/dm.bin
	python3 $(K)/tools/mkapp.py $< out/drum.dpa

host:
	$(MAKE) -C host run

clean:
	rm -rf $(B) $(K)/kboot/payload.inc
	$(MAKE) -C host clean

.PHONY: all image app host clean

-include $(OBJ:.o=.d)
