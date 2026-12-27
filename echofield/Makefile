# ECHOFIELD (the FM-1's granular sampler, MIT) on the DP-008EX: the drum
# machine's kernel (../drum_machine/kernel: audio, panel, LCD, SD, DSP
# effects, dsplib) + this application.
#
#   make            build/ef.bin (+ .elf, .map, size report)
#   make image      out/echofield.101 = stock firmware + kboot + ECHOFIELD
#   make host       PC tests against the FM-1's float engine (host/)
#   make bench      the assembly against its C models, instruction count per function in qemu (tools/bench)
#   make clean
#   LOG=1           kernel log (/KERNEL.LOG, /AUDIO.LOG, Log in the system menu)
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
FXD     := $(DM)/dsp/fx

INC := -I$(K)/include/libc -I$(K)/include -I$(K)/config -I$(K)/rtos \
       -I$(K)/third_party/fatfs -I$(K)/dsplib \
       -I$(FXD) -Icore -Iui

CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc -Wa,-I$(K)/dsplib \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
CFLAGS += -DRT_POOL=0                  # (k2.1) control blocks rt_create takes from rt_tpool (SRAM when room): no task of its own
CFLAGS += -DAUDIO_HALF_ONLY             # (k2.1) 22.05 kHz only (efrate.h): the full-rate path stays in the SDRAM (1.5 KB of SRAM)
ASFLAGS := -mcpu=5249 $(INC) -Wa,-Icore -Wa,-I$(K)/dsplib -MMD -MP
# (k2.1) the C defines reach the assembly too: rt_cf.S's RT_STATS accounting (DM_RTSTATS / DM_TEST) was left out
ASDEFS = $(filter -D%,$(CFLAGS))

ifneq ($(LOG),1)
CFLAGS += -DDM_NOLOG
else
# /CPU.LOG (the card's root), a line a second (ui/cpulog.c), each task's time, the DSP's reports (its FX_STATS, the kernel's
# DM_FXSTATS).  Not with CHECK=1: the DSP runtime does not fit its 8 KB with both FX_STATS and FX_BOOTCHECK.
# The checks are ok on the unit (2026-12-16, kernel 1.59: half-band, half-band down, dsp emac all 0)
CFLAGS += -DEF_CPULOG -DDM_RTSTATS -DDM_FXSTATS
DSPFX_DEF += -DFX_STATS
CHECK :=
endif
# CHECK=1: the boot checks of the EMAC loops (kernel.h BOOTCHECK): after a change to a loop or to the compiler flags,
# once on the unit; a mismatch stops the app.  "make clean" after switching.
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
# core/engine.c: -Os, its per-sample functions (EF_HOT) at -O2 in SRAM0
APP_C := core/engine.c core/params.c core/fxk_check.c ui/app.c ui/sounds.c ui/browse.c ui/cpulog.c
APP_S := core/grain_cf.S core/grain_emac.S core/fx_cf.S core/fx_emac.S ui/blobs.S
GEN   := $(B)/gen/factory.S $(B)/gen/factory.c

KOBJ := $(patsubst $(K)/%.c,$(B)/k/%.o,$(KSRC_C)) $(patsubst $(K)/%.S,$(B)/k/%.o,$(KSRC_S))
AOBJ := $(patsubst %.c,$(B)/%.o,$(APP_C)) $(patsubst %.S,$(B)/%.o,$(APP_S)) \
        $(B)/gen/factory_s.o $(B)/gen/factory_c.o
# the kernel's filters (fltemac_cf.S: flt_svf_emac, per sample) in SRAM0: their object's .text renamed
KOBJ := $(subst $(B)/k/dsplib/fltemac_cf.o,$(B)/k/dsplib/fltemac_cf_sram.o,$(KOBJ))
OBJ  := $(KOBJ) $(AOBJ)

all: $(B)/ef.bin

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

$(B)/k/%.o: $(K)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/k/%.o: $(K)/%.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

$(B)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

# the factory sounds (factory/*.efs, CC0): in the image, decoded when chosen
$(GEN): factory/factory.json $(wildcard factory/*.efs) tools/gen_factory.py
	@mkdir -p $(B)/gen
	python3 tools/gen_factory.py factory $(B)/gen/factory.S $(B)/gen/factory.c
$(B)/k/dsplib/fltemac_cf_sram.o: $(B)/k/dsplib/fltemac_cf.o
	$(OBJCOPY) --rename-section .text=.sram.text $< $@

$(B)/gen/factory_s.o: $(B)/gen/factory.S
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@
$(B)/gen/factory_c.o: $(B)/gen/factory.c
	$(CC) $(CFLAGS) -c $< -o $@

# DSP blobs: the kernel's prebuilt ones (kernel/blobs) + the effects runtime, built here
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

# the send effects (echo, FDN reverb, shimmer): a module on the effects DSP
# (no divide instruction there: fxlib's udiv)
$(B)/dsp/efx_echofx.bin: dspfx/echofx.c $(FXD)/mod.ld $(FXD)/fxapi.h $(FXD)/fxlib.h
	@mkdir -p $(B)/dsp
	$(CC) $(DSPFX_CFLAGS) -c $< -o $(B)/dsp/efx_echofx.o
	$(LD) -T $(FXD)/mod.ld -o $(B)/dsp/efx_echofx.elf $(B)/dsp/efx_echofx.o
	$(OBJCOPY) -O binary -j .text $(B)/dsp/efx_echofx.elf $@
	@! $(CROSS)objdump -d $(B)/dsp/efx_echofx.elf | grep -E '\s(div|rem)[su]' || (echo "divide in DSP module"; false)
	@! $(CROSS)nm -u $(B)/dsp/efx_echofx.elf | grep . || (echo "undefined symbols in DSP module"; false)
	@echo "echofx: $$(stat -c %s $@) bytes"

$(B)/ui/blobs.o: ui/blobs.S $(B)/dsp/efx_echofx.bin
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -Wa,-I$(B)/dsp -c $< -o $@

# (kernel 1.61) the link through the kernel's tools/rtsram.py: the scheduler into the SRAM left free
$(B)/ef.elf: $(OBJ) $(K)/kernel.ld $(K)/tools/rtsram.py
	python3 $(K)/tools/rtsram.py $(OBJCOPY) -- $(LD) -T $(K)/kernel.ld --gc-sections -nostdlib -Map $(B)/ef.map -o $@ $(OBJ)
	$(SIZE) $@
	@python3 tools/sramsize.py $@

$(B)/ef.bin: $(B)/ef.elf
	$(OBJCOPY) -O binary $< $@
	@python3 $(K)/tools/kcheck.py $< $@

IMAGE := out/echofield.101

# kboot (dual boot loader) built from a copy (kboot/: the payload LZ4-compressed,
# in the app extension: the kernel does not fit the stock loader's RAM window)
image: $(B)/ef.bin
	@mkdir -p out $(B)/kboot
	cp kboot/kboot.S kboot/patch.toml kboot/unlz.c $(K)/kboot/keyscan.c $(B)/kboot/
	python3 tools/mkpayload_lz.py $(B)/ef.bin $(B)/kboot/payload.inc
	$(FW) build $(B)/kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)

# the same kernel + application as a program for the launcher (../launcher): a file for the card's /APPS
app: $(B)/ef.bin
	python3 $(K)/tools/mkapp.py $< out/echofield.dpa

host:
	$(MAKE) -C host run

bench:
	tools/bench/grain_check.sh
	tools/bench/fx_check.sh
	tools/bench/run.sh 16 100 0

clean:
	rm -rf $(B)
	$(MAKE) -C host clean

.PHONY: all image app host bench clean

-include $(OBJ:.o=.d)
