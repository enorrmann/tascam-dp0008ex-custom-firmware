# SLOOP (the M-VAVE FM-1 groovebox firmware by Leo Kuroshita / isod89, GPL-3.0) on the DP-008EX: the drum
# machine's kernel (../drum_machine/kernel: audio at 22.05 kHz, panel, LCD, SD, DSP effects) + SLOOP's core
# (core/, one unit: port/sloop.c) + this application (ui/).
#
#   make            build/sl.bin (+ .elf, .map, the SRAM report)
#   make image      out/sloop.101 = stock firmware + kboot + SLOOP, and out/sdroot/SLOOP/SAMPLES.BIN for the card
#   make host       PC tests (host/: the core at 22.05 kHz, the DSP module against SLOOP's own buses)
#   make clean
#   LOG=1           kernel log (/KERNEL.LOG, /AUDIO.LOG, Log in the system menu) and /SLOOP/CPU.LOG (ui/cpulog.c)
#                   and the boot checks (CHECK=1: the emulator's smoke test reads their "slk:" line)
#   CHECK=1         the boot checks of the EMAC forms (kernel.h BOOTCHECK): a mismatch stops the app
#
# Needs: binutils-m68k-linux-gnu gcc-m68k-linux-gnu python3 (numpy for the sample sets).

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
FXD     := $(DM)/dsp/fx
GEN     := $(B)/gen

# the render rate: the kernel's half-rate mode (kernel/src/audio.c fill_half)
SLOOP_FS := 22050

INC := -I$(K)/include/libc -I$(K)/include -I$(K)/config -I$(K)/rtos \
       -I$(K)/third_party/fatfs -I$(K)/dsplib \
       -I$(FXD) -Iport -Icore -Iui -I$(GEN)

CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc -Wa,-I$(K)/dsplib \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
CFLAGS += -DRT_POOL=0                  # (k2.1) control blocks rt_create takes from rt_tpool (SRAM when room): no task of its own
ASFLAGS := -mcpu=5249 $(INC) -Wa,-I$(K)/dsplib -MMD -MP
# (k2.1) the C defines reach the assembly too: rt_cf.S's RT_STATS accounting (DM_RTSTATS / DM_TEST) was left out
ASDEFS = $(filter -D%,$(CFLAGS))
CFLAGS += -DAUDIO_HALF_ONLY             # kernel 1.56: SLOOP runs at 22.05 kHz only, the full-rate path stays in the SDRAM
CFLAGS += -DAUDIO_BUF_SRAM1             # kernel 2.2: the render's block in SRAM1 (SRAM0 is full: it was 92 B over)

ifneq ($(LOG),1)
CFLAGS += -DDM_NOLOG
else
CFLAGS += -DSL_CPULOG -DDM_RTSTATS       # /SLOOP/CPU.LOG, a line a second (ui/cpulog.c), with each task's time
CHECK := 1
endif
ifeq ($(CHECK),1)
CFLAGS += -DDM_BOOTCHECK
DSPFX_DEF += -DFX_BOOTCHECK
endif

# ---- kernel (shared with the drum machine) ----
KERNEL_C := main.c cpu.c log.c printf.c libc.c dmacopy.c panic.c qspi.c lcd.c gfx.c panel.c \
            sd.c sdhost.c usb.c fs.c mempool.c audio.c dsp.c dspfx.c uikit.c sys.c \
            dsplib_init.c kfile.c ctl.c fxui.c
DSPLIB_C := fltemac.c flttab.c dsptab.c dsputil.c
KSRC_C := $(addprefix $(K)/src/,$(KERNEL_C)) $(K)/rtos/rt.c $(K)/rtos/heap.c \
          $(K)/third_party/fatfs/ff.c $(K)/third_party/fatfs/ffunicode.c \
          $(addprefix $(K)/dsplib/,$(DSPLIB_C))
KSRC_S := $(K)/src/start.S $(K)/rtos/rt_cf.S $(K)/src/dsp_blobs.S $(K)/dsplib/fltemac_cf.S

# ---- application ----
# port/sloop.c: SLOOP's core as one unit, -O2 (the audio path; SL_HOT functions in SRAM0)
APP_C := ui/app.c ui/cpulog.c port/lib64.c port/slk_check.c
APP_S := ui/blobs.S port/slk_emac.S
GENH  := $(GEN)/felucca_tables.h $(GEN)/felucca_samples.h $(GEN)/felucca_drumkits.h $(GEN)/felucca_fm6.h

KOBJ := $(patsubst $(K)/%.c,$(B)/k/%.o,$(KSRC_C)) $(patsubst $(K)/%.S,$(B)/k/%.o,$(KSRC_S))
AOBJ := $(B)/port/sloop_hot.o $(patsubst %.c,$(B)/%.o,$(APP_C)) $(patsubst %.S,$(B)/%.o,$(APP_S))
OBJ  := $(KOBJ) $(AOBJ)

all: $(B)/sl.bin

# the objects follow the build's flags: a release after LOG=1 (or CHECK=1) rebuilds them all, no mixed image
FSTAMP := $(B)/flags.txt
FLAGS_NOW := $(CFLAGS) | $(ASFLAGS) | $(DSPFX_DEF)
ifneq ($(file < $(FSTAMP)),$(FLAGS_NOW))
$(shell mkdir -p $(B))
$(file > $(FSTAMP),$(FLAGS_NOW))
endif
$(OBJ) $(B)/port/sloop.o $(B)/k/dsplib/fltemac_cf.o $(B)/dsp/dsp_fxrt.bin: $(FSTAMP)

$(B)/k/third_party/%.o: CFLAGS += -w
$(B)/k/src/sdhost.o: CFLAGS += -O2

$(B)/k/%.o: $(K)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/k/%.o: $(K)/%.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

$(B)/port/sloop.o: port/sloop.c $(GENH)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O2 -Wno-sign-compare -Wno-unused-function -Wno-unused-variable -Wno-maybe-uninitialized \
	      -Wno-implicit-fallthrough -Wno-type-limits -Wno-missing-field-initializers -c $< -o $@

$(B)/ui/app.o: $(GENH)

$(B)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

# ---- SLOOP's generated tables, at the render rate (tools/: SLOOP's generators, SLOOP_FS added) ----
$(GEN)/felucca_tables.h: tools/gen_tables.py
	@mkdir -p $(GEN)
	SLOOP_FS=$(SLOOP_FS) python3 $< $@
# the sample sets: the header here, the ADPCM data to the card (/SLOOP/SAMPLES.BIN: it does not fit the image)
$(GEN)/felucca_samples.h $(GEN)/SAMPLES.BIN &: tools/gen_samples.py tools/sampleio.py tools/gen_waves.py $(wildcard assets/samples-cc0/*/*)
	@mkdir -p $(GEN)
	SLOOP_FS=$(SLOOP_FS) SLOOP_SMP_BIN=$(GEN)/SAMPLES.BIN python3 tools/gen_samples.py $(GEN)/felucca_samples.h
$(GEN)/felucca_drumkits.h: tools/gen_drumkits.py tools/drumkit_levels.json
	@mkdir -p $(GEN)
	SLOOP_FS=$(SLOOP_FS) python3 $< $@
$(GEN)/felucca_fm6.h: tools/gen_fm6_patches.py
	@mkdir -p $(GEN)
	python3 $< $@

# ---- DSP blobs: the kernel's prebuilt ones (kernel/blobs) + the effects runtime, built here ----
DSPP_CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdlib -fno-pic \
               -fomit-frame-pointer -fno-asynchronous-unwind-tables -Wall -Wextra
DSPFX_CFLAGS := $(DSPP_CFLAGS) -O2 -I$(FXD) -I$(K)/dsplib -fno-tree-loop-distribute-patterns -fno-common
$(B)/dsp/dsp_fxrt.bin: $(FXD)/rt_start.S $(FXD)/rt.c $(FXD)/rt.ld $(FXD)/fxapi.h
	@mkdir -p $(B)/dsp
	$(CC) $(DSPFX_CFLAGS) -c $(FXD)/rt_start.S -o $(B)/dsp/fxrt_start.o
	$(CC) $(DSPFX_CFLAGS) $(DSPFX_DEF) -c $(FXD)/rt.c -o $(B)/dsp/fxrt.o
	$(LD) -T $(FXD)/rt.ld -o $(B)/dsp/fxrt.elf $(B)/dsp/fxrt_start.o $(B)/dsp/fxrt.o
	$(OBJCOPY) -O binary $(B)/dsp/fxrt.elf $@

$(B)/k/src/dsp_blobs.o: $(K)/src/dsp_blobs.S $(B)/dsp/dsp_fxrt.bin $(wildcard $(K)/blobs/*.bin)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -Wa,-I$(DM) -c $< -o $@

# the send effects (the delay, the FDN reverb, FREEZE): a module on the effects DSP
$(B)/dsp/efx_sloopfx.bin: dspfx/sloopfx.c $(FXD)/mod.ld $(FXD)/fxapi.h $(FXD)/fxlib.h $(K)/dsplib/cfint.h $(B)/gen/felucca_tables.h
	@mkdir -p $(B)/dsp
	$(CC) $(DSPFX_CFLAGS) -I$(B)/gen -c $< -o $(B)/dsp/efx_sloopfx.o
	$(LD) -T $(FXD)/mod.ld -o $(B)/dsp/efx_sloopfx.elf $(B)/dsp/efx_sloopfx.o
	$(OBJCOPY) -O binary -j .text $(B)/dsp/efx_sloopfx.elf $@
	@! $(CROSS)objdump -d $(B)/dsp/efx_sloopfx.elf | grep -E '\s(div|rem)[su]' || (echo "divide in DSP module"; false)
	@! $(CROSS)nm -u $(B)/dsp/efx_sloopfx.elf | grep . || (echo "undefined symbols in DSP module"; false)
	@echo "sloopfx: $$(stat -c %s $@) bytes"

$(B)/ui/blobs.o: ui/blobs.S $(B)/dsp/efx_sloopfx.bin
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -Wa,-I$(B)/dsp -c $< -o $@

# the core's data the audio reads every block, moved to SRAM0 (tools/hotdata.py, run on a first link without the
# move: always up to date; build/hot_list.txt says what and who reads it)
OBJ0 := $(subst $(B)/port/sloop_hot.o,$(B)/port/sloop.o,$(OBJ))
$(B)/sl0.elf: $(OBJ0) $(K)/kernel.ld
	$(LD) -T $(K)/kernel.ld --gc-sections -nostdlib -o $@ $(OBJ0)
# the core's code that runs every block (and per voice), out of the 8 KB I-cache's refills (PORTING.md rules 18, 19):
# whole functions, by their section (-ffunction-sections). HOT1: SRAM1's top 12 KB; HOT0: SRAM0 (what the data left).
# Chosen from tools/bench/run.sh (the code run per block) and the CPU log; build/sl.map shows the room left.
HOT1 := drums_mix fm6_render slicer_track fm6_block fm6_done
HOT0 := mix_part_run.constprop.0 mix_post esync_coef djf_block
$(B)/hot.txt: $(B)/sl0.elf tools/hotdata.py Makefile
	python3 tools/hotdata.py $< $(B)/port/sloop.o > $@
	for f in $(HOT1); do echo "--rename-section .text.$$f=.sram1.text.$$f" >> $@; done
	for f in $(HOT0); do echo "--rename-section .text.$$f=.sram.text.hot.$$f" >> $@; done
	python3 tools/hotdata.py $< $(B)/port/sloop.o --list > $(B)/hot_list.txt
$(B)/port/sloop_hot.o: $(B)/port/sloop.o $(B)/hot.txt
	$(OBJCOPY) @$(B)/hot.txt $< $@

# the engines' per-sample functions copied to SRAM at run time (core/engines.c eng_code, PORTING.md rule 24): their
# sizes from the first link, each checked position independent (tools/ovl.py)
$(B)/ovl.txt: $(B)/sl0.elf tools/ovl.py
	python3 tools/ovl.py $< $(B)/port/sloop.o > $@

# (kernel 1.61) the link through the kernel's tools/rtsram.py: the scheduler into the SRAM left free
$(B)/sl.elf: $(OBJ) $(K)/kernel.ld $(B)/ovl.txt $(K)/tools/rtsram.py
	python3 $(K)/tools/rtsram.py $(OBJCOPY) -- $(LD) -T $(K)/kernel.ld --gc-sections -nostdlib -Map $(B)/sl.map @$(B)/ovl.txt -o $@ $(OBJ)
	$(SIZE) $@
	@python3 tools/sramsize.py $@
	@python3 tools/ovl.py --check $@

$(B)/sl.bin: $(B)/sl.elf
	$(OBJCOPY) -O binary $< $@
	@python3 $(K)/tools/kcheck.py $< $@

IMAGE := out/sloop.101

# kboot (dual boot loader) built from a copy (kboot/: the payload LZ4-compressed, in the app extension)
image: $(B)/sl.bin $(GEN)/SAMPLES.BIN
	@mkdir -p out/sdroot/SLOOP $(B)/kboot
	cp kboot/kboot.S kboot/patch.toml kboot/unlz.c $(K)/kboot/keyscan.c $(B)/kboot/
	python3 tools/mkpayload_lz.py $(B)/sl.bin $(B)/kboot/payload.inc
	$(FW) build $(B)/kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)
	cp $(GEN)/SAMPLES.BIN out/sdroot/SLOOP/SAMPLES.BIN

# the same kernel + application as a program for the launcher (../launcher): a file for the card's /APPS
app: $(B)/sl.bin $(GEN)/SAMPLES.BIN
	python3 $(K)/tools/mkapp.py $< out/sloop.dpa

host:
	$(MAKE) -C host run

clean:
	rm -rf $(B)
	-$(MAKE) -C host clean

.PHONY: all image app host clean

-include $(OBJ0:.o=.d)
