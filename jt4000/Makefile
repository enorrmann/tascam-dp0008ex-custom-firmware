# JT-4000 synth for the DP-008EX: the drum machine's kernel (../drum_machine/kernel,
# with its services: dsplib, kfile, ctl, fxui, dspfx...) + this application.
#
#   make            build/jt.bin (+ .elf, .map, size report)
#   make image      out/jt4000.101 = stock firmware + kboot + JT-4000
#   make host       PC build of the core + tests (host/), WAV renders in host/out
#   make clean
#   LOG=1           kernel log (/KERNEL.LOG, /AUDIO.LOG, Log in the system menu)
#   TEST=1          kernel test screens and measurements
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
B       := build
K       := $(DM)/kernel

INC := -I$(K)/include/libc -I$(K)/include -I$(K)/config -I$(K)/rtos \
       -I$(K)/third_party/fatfs -I$(K)/dsplib \
       -I$(DM)/dsp/fx -Icore -Iui -Ieng -I$(TOP)/tracker

CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc -Wa,-I$(K)/dsplib \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
CFLAGS += -DRT_POOL=0                  # (k2.1) control blocks rt_create takes from rt_tpool (SRAM when room): no task of its own
CFLAGS += -DAUDIO_FULL_ONLY             # (k2.1) 44.1 kHz only: no half-rate path in the kernel (1.7 KB of SRAM)
ASFLAGS := -mcpu=5249 $(INC) -MMD -MP
# (k2.1) the C defines reach the assembly too: rt_cf.S's RT_STATS accounting (DM_RTSTATS / DM_TEST) was left out
ASDEFS = $(filter -D%,$(CFLAGS))

ifneq ($(LOG),1)
CFLAGS += -DDM_NOLOG
endif
# CHECK=1: the boot checks of the EMAC loops (kernel.h BOOTCHECK): after a change to a loop or to the compiler flags,
# once on the unit; a mismatch stops the app.  "make clean" after switching.
CFLAGS += -DAUDIO_AUX_SRAM1M      # the kernel's third send (audio.c): SRAM1's high area is full here, its middle free
ifeq ($(CHECK),1)
CFLAGS += -DDM_BOOTCHECK
DSPFX_DEF += -DFX_BOOTCHECK
endif
ifeq ($(TEST),1)
CFLAGS += -DDM_TEST
DSPFX_DEF += -DFX_STATS
endif

# ---- kernel (shared with the drum machine) ----
KERNEL_C := main.c cpu.c log.c printf.c libc.c dmacopy.c panic.c qspi.c lcd.c gfx.c panel.c \
            sd.c sdhost.c usb.c fs.c mempool.c audio.c dsp.c dspfx.c uikit.c sys.c \
            dsplib_init.c kfile.c ctl.c fxui.c
ifeq ($(TEST),1)
KERNEL_C += dspprobe.c
endif
DSPLIB_C := fltemac.c flttab.c dsptab.c dsputil.c
KSRC_C := $(addprefix $(K)/src/,$(KERNEL_C)) $(K)/rtos/rt.c $(K)/rtos/heap.c \
          $(K)/third_party/fatfs/ff.c $(K)/third_party/fatfs/ffunicode.c \
          $(addprefix $(K)/dsplib/,$(DSPLIB_C))
KSRC_S := $(K)/src/start.S $(K)/rtos/rt_cf.S $(K)/src/dsp_blobs.S $(K)/dsplib/fltemac_cf.S

# ---- application ----
# the ported engines in the build (the JT-4000 engine always is); the rest
# stay in eng/, out of the image.  All of them:
#   trance acid acid2 wavetable drone soundbox gatehouse choir speak groove strum
#   rungler spore zapbox bioswarm override
ENGINES ?= trance acid acid2 wavetable soundbox
ENG_UP  := $(shell echo $(ENGINES) | tr a-z A-Z)
CFLAGS  += $(addprefix -DENG_,$(ENG_UP))
ENG_STAMP := $(B)/engines.txt                # rebuilt when the list changes
$(shell mkdir -p $(B); echo '$(ENGINES)' | cmp -s - $(ENG_STAMP) || echo '$(ENGINES)' > $(ENG_STAMP))
APP_C := core/patch.c core/factory.c core/synth.c core/player.c ui/app.c ui/xeng_ui.c ui/jtrk.c \
         eng/xdsp.c eng/xhost.c eng/xport.c $(addprefix eng/,$(addsuffix .c,$(ENGINES))) \
         $(if $(filter choir speak groove,$(ENGINES)),eng/xlpc.c)
APP_S := ui/jfx_blobs.S $(if $(filter trance,$(ENGINES)),eng/trance_cf.S)

# tracker library (shared with the drum machine, ../tracker)
TRK   := $(TOP)/tracker
TRK_C := tracker.c trk_play.c trk_phrase.c trk_chords.c

# kernel objects under build/k/, the app's under build/
KOBJ := $(patsubst $(K)/%.c,$(B)/k/%.o,$(KSRC_C)) $(patsubst $(K)/%.S,$(B)/k/%.o,$(KSRC_S))
AOBJ := $(patsubst %.c,$(B)/%.o,$(APP_C)) $(patsubst %.S,$(B)/%.o,$(APP_S))
OBJ  := $(KOBJ) $(AOBJ) $(addprefix $(B)/tracker/,$(TRK_C:.c=.o))

all: $(B)/jt.bin

# the objects follow the build's flags: a release after LOG=1 (or CHECK=1) rebuilds them all, no mixed image
FSTAMP := $(B)/flags.txt
FLAGS_NOW := $(CFLAGS) | $(ASFLAGS) | $(DSPFX_DEF)
ifneq ($(file < $(FSTAMP)),$(FLAGS_NOW))
$(shell mkdir -p $(B))
$(file > $(FSTAMP),$(FLAGS_NOW))
endif
$(OBJ) $(B)/k/dsplib/fltemac_cf.o $(B)/dsp/dsp_fxrt.bin: $(FSTAMP)

$(B)/k/third_party/%.o: CFLAGS += -w
$(B)/k/src/sdhost.o: CFLAGS += -O2
$(B)/core/synth.o: CFLAGS += -O2
$(B)/eng/trance.o $(patsubst %.c,$(B)/%.o,$(filter eng/%,$(APP_C))): CFLAGS += -O2

$(B)/k/%.o: $(K)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/k/%.o: $(K)/%.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

$(B)/tracker/%.o: $(TRK)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/eng/%.o: eng/%.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

# DSP blobs: the prebuilt ones of the kernel (kernel/blobs, paths relative
# to the drum machine folder) + the effects runtime, built here
DSPP_CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdlib -fno-pic \
               -fomit-frame-pointer -fno-asynchronous-unwind-tables -Wall -Wextra
DSPFX_CFLAGS := $(DSPP_CFLAGS) -O2 -I$(DM)/dsp/fx -I$(K)/dsplib -fno-tree-loop-distribute-patterns -fno-common
FXD := $(DM)/dsp/fx
$(B)/dsp/dsp_fxrt.bin: $(FXD)/rt_start.S $(FXD)/rt.c $(FXD)/rt.ld $(FXD)/fxapi.h
	@mkdir -p $(B)/dsp
	$(CC) $(DSPFX_CFLAGS) -c $(FXD)/rt_start.S -o $(B)/dsp/fxrt_start.o
	$(CC) $(DSPFX_CFLAGS) $(DSPFX_DEF) -c $(FXD)/rt.c -o $(B)/dsp/fxrt.o
	$(LD) -T $(FXD)/rt.ld -o $(B)/dsp/fxrt.elf $(B)/dsp/fxrt_start.o $(B)/dsp/fxrt.o
	$(OBJCOPY) -O binary $(B)/dsp/fxrt.elf $@

$(B)/k/src/dsp_blobs.o: $(K)/src/dsp_blobs.S $(B)/dsp/dsp_fxrt.bin $(wildcard $(K)/blobs/*.bin)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -Wa,-I$(DM) -c $< -o $@

# the engines' own DSP effect modules (dspfx/, built as the kernel's dsp/fx ones)
JFX := gatevrb spiral sbgrains
$(B)/dsp/jfx_%.bin: dspfx/%.c dspfx/jtfx.h $(FXD)/mod.ld $(FXD)/fxapi.h $(FXD)/fxlib.h $(FXD)/rev_core.h $(FXD)/dly_core.h $(K)/dsplib/cfint.h
	@mkdir -p $(B)/dsp
	$(CC) $(DSPFX_CFLAGS) -c $< -o $(B)/dsp/jfx_$*.o
	$(LD) -T $(FXD)/mod.ld -o $(B)/dsp/jfx_$*.elf $(B)/dsp/jfx_$*.o
	$(OBJCOPY) -O binary -j .text $(B)/dsp/jfx_$*.elf $@
	@! $(CROSS)objdump -d $(B)/dsp/jfx_$*.elf | grep -E '\s(div|rem)[su]' || (echo "divide in DSP module"; false)

$(B)/ui/jfx_blobs.o: ui/jfx_blobs.S $(patsubst %,$(B)/dsp/jfx_%.bin,$(JFX))
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -Wa,-I$(B)/dsp -c $< -o $@

$(B)/ui/xeng_ui.o: $(ENG_STAMP)
$(B)/jt.ld: $(K)/kernel.ld tools/mkld.py $(ENG_STAMP)
	@mkdir -p $(dir $@)
	python3 tools/mkld.py $< $@ jt $(ENGINES)

# (kernel 1.61) the link through the kernel's tools/rtsram.py: the scheduler into the SRAM left free
$(B)/jt.elf: $(OBJ) $(B)/jt.ld $(K)/tools/rtsram.py
	python3 $(K)/tools/rtsram.py $(OBJCOPY) -- $(LD) -T $(B)/jt.ld --gc-sections -nostdlib -Map $(B)/jt.map -o $@ $(OBJ)
	$(SIZE) $@

$(B)/jt.bin: $(B)/jt.elf
	$(OBJCOPY) -O binary $< $@
	@python3 $(K)/tools/kcheck.py $< $@

IMAGE := out/jt4000.101

# kboot (dual boot loader) built from a copy, so the drum machine's
# kernel/kboot/payload.inc is left alone.  The JT-4000's kboot (kboot/:
# kboot.S, patch.toml, unlz.c; keyscan.c is the kernel's) inflates an LZ4
# payload: the kernel as it is no longer fits the stock loader's RAM window
image: $(B)/jt.bin
	@mkdir -p out $(B)/kboot
	cp kboot/kboot.S kboot/patch.toml kboot/unlz.c $(K)/kboot/keyscan.c $(B)/kboot/
	python3 tools/mkpayload_lz.py $(B)/jt.bin $(B)/kboot/payload.inc
	$(FW) build $(B)/kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)

# the same kernel + application as a program for the launcher (../launcher): a file for the card's /APPS
app: $(B)/jt.bin
	python3 $(K)/tools/mkapp.py $< out/jt4000.dpa

host:
	$(MAKE) -C host run

clean:
	rm -rf $(B)
	$(MAKE) -C host clean

.PHONY: all image app host clean

-include $(OBJ:.o=.d)
