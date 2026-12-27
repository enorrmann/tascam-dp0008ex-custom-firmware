# usbprobe: a firmware that listens to the SD card bus while the DP-008EX's USB card-reader chip starts the card,
# decodes the SD commands it sends (clock, order, arguments: a fingerprint of the chip) and writes them to the card
# (/USBPROBE/PROBE.LOG, the raw capture /USBPROBE/CAP.BIN). README.md.
#
#   make            build/up.bin
#   make image      out/usbprobe.101 = stock firmware + kboot + this kernel app
#   make host       the decoder's PC test (host/: a synthetic SD start-up through the capture format)
#   make clean
#
# The drum machine's kernel (../drum_machine/kernel) with the log on (LOG=0 to leave it out).
# (k2.1) LTO=1 (the default; LTO=0 to leave it out): the C compiled as one program before the link, as PADLOOP's LTO=1
# (its Makefile): RTBENCH times the kernel as the ports will build it.  The capture loop (app.c) stays out of it: its
# sampling rate is the -O2 code's.

CROSS   ?= m68k-linux-gnu-
CC      := $(CROSS)gcc
LD      := $(CROSS)ld
OBJCOPY := $(CROSS)objcopy
SIZE    := $(CROSS)size
GCCINC  := $(shell $(CC) -print-file-name=include)

TOP     := ..
DM      := $(TOP)/drum_machine
FW      := python3 $(TOP)/fwkit/fw.py
LTO     ?= 1
ifeq ($(LTO),1)
B       := build_lto
else
B       := build
endif
K       := $(DM)/kernel
FXD     := $(DM)/dsp/fx

INC := -I$(K)/include/libc -I$(K)/include -I$(K)/config -I$(K)/rtos \
       -I$(K)/third_party/fatfs -I$(K)/dsplib -I$(FXD) -I.

CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc -Wa,-I$(K)/dsplib \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
CFLAGS += -DRT_POOL=0                  # (k2.1) control blocks rt_create takes from rt_tpool (SRAM when room): RTBENCH's "sd" tasks are the SDRAM's
CFLAGS += -DAUDIO_FULL_ONLY             # (k2.1) 44.1 kHz only: no half-rate path in the kernel (1.7 KB of SRAM)
ifeq ($(LTO),1)
CFLAGS += -flto -flto-partition=one -fno-fat-lto-objects
endif
ASFLAGS := -mcpu=5249 $(INC) -Wa,-I$(K)/dsplib -MMD -MP
# (k2.1) the C defines reach the assembly too: rt_cf.S's RT_STATS accounting (DM_RTSTATS / DM_TEST) was left out
ASDEFS = $(filter -D%,$(CFLAGS))
ifeq ($(LOG),0)
CFLAGS += -DDM_NOLOG
endif
# CHECK=1: the boot checks of the EMAC loops (kernel.h BOOTCHECK): after a change to a loop or to the compiler flags,
# once on the unit; a mismatch stops the app.  "make clean" after switching.
ifeq ($(CHECK),1)
CFLAGS += -DDM_BOOTCHECK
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

APP_C := app.c sddec.c bench.c rtbench.c

KOBJ := $(patsubst $(K)/%.c,$(B)/k/%.o,$(KSRC_C)) $(patsubst $(K)/%.S,$(B)/k/%.o,$(KSRC_S))
AOBJ := $(patsubst %.c,$(B)/%.o,$(APP_C)) $(B)/bench_cf.o
OBJ  := $(KOBJ) $(AOBJ)
# the assembly's objects and app.o (the capture loop, never LTO), and the C's
SOBJ := $(filter $(patsubst $(K)/%.S,$(B)/k/%.o,$(KSRC_S)) $(B)/bench_cf.o $(B)/app.o,$(OBJ))
COBJ := $(filter-out $(SOBJ),$(OBJ))
ifeq ($(LTO),1)
# a whole-program link first (the plugin sees what the assembly calls), its LTRANS assembly kept and assembled into
# lto.o, then the link as always (rtsram.py, kcheck): ../padloop/Makefile
LOBJ := $(B)/lto.o $(SOBJ)
$(B)/lto.o: $(COBJ) $(SOBJ) $(K)/kernel.ld
	@rm -rf $(B)/wp && mkdir -p $(B)/wp
	$(CC) $(filter-out -MMD -MP,$(CFLAGS)) -nostdlib -T $(K)/kernel.ld -Wl,--gc-sections -Wl,--no-warn-rwx-segments \
	    -save-temps=obj -o $(B)/wp/full.elf $(COBJ) $(SOBJ)
	$(CC) $(filter-out -MMD -MP -flto%,$(CFLAGS)) -c $(B)/wp/full.elf.ltrans0.ltrans.s -o $@
else
LOBJ := $(OBJ)
endif

all: $(B)/up.bin

$(B)/k/third_party/%.o: CFLAGS += -w
$(B)/k/src/sdhost.o: CFLAGS += -O2

$(B)/k/%.o: $(K)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/k/%.o: $(K)/%.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@

# the capture loop at -O2 (its sampling rate)
$(B)/app.o: CFLAGS += -O2 -fno-lto
$(B)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# the emulator calibration's micro-benchmarks (tools/genbench.py: the table of tests)
$(B)/bench_cf.S $(B)/bench_tab.h: tools/genbench.py
	@mkdir -p $(B)
	python3 tools/genbench.py $(B)/bench_cf.S $(B)/bench_tab.h
$(B)/bench_cf.o: $(B)/bench_cf.S
	$(CC) $(ASFLAGS) $(ASDEFS) -c $< -o $@
$(B)/bench.o: $(B)/bench_tab.h
$(B)/bench.o: CFLAGS += -I$(B)

# ---- the kernel's DSP blobs need the effects runtime (not used here: the DSP is never started) ----
DSPFX_CFLAGS := -mcpu=5249 -malign-int -O2 -std=gnu11 -ffreestanding -fno-builtin -nostdlib -fno-pic -fomit-frame-pointer \
                -fno-asynchronous-unwind-tables -Wall -Wextra -I$(FXD) -I$(K)/dsplib -fno-tree-loop-distribute-patterns \
                -fno-common
$(B)/dsp/dsp_fxrt.bin: $(FXD)/rt_start.S $(FXD)/rt.c $(FXD)/rt.ld $(FXD)/fxapi.h
	@mkdir -p $(B)/dsp
	$(CC) $(DSPFX_CFLAGS) -c $(FXD)/rt_start.S -o $(B)/dsp/fxrt_start.o
	$(CC) $(DSPFX_CFLAGS) -c $(FXD)/rt.c -o $(B)/dsp/fxrt.o
	$(LD) -T $(FXD)/rt.ld -o $(B)/dsp/fxrt.elf $(B)/dsp/fxrt_start.o $(B)/dsp/fxrt.o
	$(OBJCOPY) -O binary $(B)/dsp/fxrt.elf $@

$(B)/k/src/dsp_blobs.o: $(K)/src/dsp_blobs.S $(B)/dsp/dsp_fxrt.bin $(wildcard $(K)/blobs/*.bin)
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -Wa,-I$(DM) -c $< -o $@

# (kernel 1.61) the link through the kernel's tools/rtsram.py: the scheduler into the SRAM left free
$(B)/up.elf: $(LOBJ) $(K)/kernel.ld $(K)/tools/rtsram.py
	python3 $(K)/tools/rtsram.py $(OBJCOPY) -- $(LD) -T $(K)/kernel.ld --gc-sections -nostdlib -Map $(B)/up.map -o $@ $(LOBJ)
	$(SIZE) $@

$(B)/up.bin: $(B)/up.elf
	$(OBJCOPY) -O binary $< $@
	@python3 $(K)/tools/kcheck.py $< $@

IMAGE := out/usbprobe.101

image: $(B)/up.bin
	@mkdir -p out $(B)/kboot
	cp kboot/kboot.S kboot/patch.toml kboot/unlz.c $(K)/kboot/keyscan.c $(B)/kboot/
	python3 tools/mkpayload_lz.py $(B)/up.bin $(B)/kboot/payload.inc
	$(FW) build $(B)/kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)

# the same kernel + application as a program for the launcher (../launcher): a file for the card's /APPS
app: $(B)/up.bin
	python3 $(K)/tools/mkapp.py $< out/usbprobe.dpa

host:
	$(MAKE) -C host run

clean:
	rm -rf build build_lto
	-$(MAKE) -C host clean

.PHONY: all image app host clean

-include $(OBJ:.o=.d)
