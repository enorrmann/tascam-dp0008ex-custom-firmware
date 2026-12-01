# DP-008EX drum machine: kernel (kernel/) + application (app/) in one image.
#
#   make            build/dm.bin (+ .elf, .map, size report)
#   make image      out/DP008E22_drum.101 = stock firmware + kboot + drum machine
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

INC := -I$(K)/include/libc -I$(K)/include -I$(K)/config -I$(K)/port \
       -I$(K)/third_party/freertos/include -I$(K)/third_party/fatfs \
       -Iapp/core -Iapp/ui -I$(TRK)

CFLAGS := -mcpu=5249 -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
ASFLAGS := -mcpu=5249 $(INC) -MMD -MP

# make NOLOG=1 ...: release build without any logging (no klog lines, no
# /KERNEL.LOG, /AUDIO.LOG or /CPU.LOG, no "Log" in the system menu).
# After switching NOLOG run "make clean" (objects do not track the flag).
ifeq ($(NOLOG),1)
CFLAGS += -DDM_NOLOG
endif

# ---- kernel: drivers, RTOS, file system, system services ----
KERNEL_C := main.c cpu.c log.c printf.c libc.c panic.c qspi.c lcd.c gfx.c panel.c \
            sd.c sdhost.c usb.c fs.c mempool.c stream.c audio.c dsp.c dspprobe.c uikit.c sys.c
SRC_C := $(addprefix $(K)/src/,$(KERNEL_C)) \
         $(K)/port/port.c \
         $(K)/third_party/freertos/tasks.c $(K)/third_party/freertos/queue.c \
         $(K)/third_party/freertos/list.c $(K)/third_party/freertos/portable/MemMang/heap_4.c \
         $(K)/third_party/fatfs/ff.c $(K)/third_party/fatfs/ffunicode.c
SRC_S := $(K)/src/start.S $(K)/port/portasm.S $(K)/src/dsp_blobs.S \
         app/core/mixspan_cf.S

# ---- application: portable core + device UI ----
SRC_C += app/core/util.c app/core/wav.c app/core/smplib.c app/core/sstream.c app/core/wavconv.c app/core/rstab.c app/core/engine.c app/core/wavetable.c app/core/freeze.c app/core/wttab.c app/core/flttab.c \
         app/core/ini.c app/core/files.c app/core/patfile.c app/core/tables.c app/core/mixspan_check.c \
         app/ui/io_fatfs.c app/ui/app.c app/ui/screens.c app/ui/mixspan_sel.c app/ui/scr_tracker.c app/ui/scr_project.c app/ui/bgcopy.c app/ui/strmtask.c app/ui/scr_sample.c app/ui/cpulog.c

# tracker library (shared, lives outside this project)
TRK_C := tracker.c trk_play.c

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

$(B)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

# own DSP program: loaded by the DSP's resident loader at DSP 0x708ac0
$(K)/blobs/dsp_own.bin: dsp/dsp_own.S
	@mkdir -p $(B)/dsp
	$(CROSS)as -mcpu=5249 -o $(B)/dsp/dsp_own.o $<
	$(LD) -Ttext=0x708ac0 -e 0x708c38 -o $(B)/dsp/dsp_own.elf $(B)/dsp/dsp_own.o
	$(OBJCOPY) -O binary $(B)/dsp/dsp_own.elf $@
	@test $$(stat -c %s $@) -eq 8408 || (echo "dsp_own.bin must be 0x20d8 bytes"; false)

# DSP probe (kernel 1.07): sent by the second-stage loader of dsp_own to DSP 0x70B000
DSPP_CFLAGS := -mcpu=5249 -Os -std=gnu11 -ffreestanding -fno-builtin -nostdlib -fno-pic \
               -fomit-frame-pointer -fno-asynchronous-unwind-tables -Wall -Wextra
$(K)/blobs/dsp_probe.bin: dsp/probe/start.S dsp/probe/probe.c dsp/probe/probe.ld
	@mkdir -p $(B)/dsp
	$(CC) $(DSPP_CFLAGS) -c dsp/probe/start.S -o $(B)/dsp/probe_start.o
	$(CC) $(DSPP_CFLAGS) -c dsp/probe/probe.c -o $(B)/dsp/probe.o
	$(LD) -T dsp/probe/probe.ld -o $(B)/dsp/probe.elf $(B)/dsp/probe_start.o $(B)/dsp/probe.o
	$(OBJCOPY) -O binary $(B)/dsp/probe.elf $@

$(B)/$(K)/src/dsp_blobs.o: $(K)/blobs/dsp_own.bin $(K)/blobs/dsp_probe.bin

$(B)/dm.elf: $(OBJ) $(K)/kernel.ld
	$(LD) -T $(K)/kernel.ld --gc-sections -nostdlib -Map $(B)/dm.map -o $@ $(OBJ)
	$(SIZE) $@

$(B)/dm.bin: $(B)/dm.elf
	$(OBJCOPY) -O binary $< $@
	@python3 $(K)/tools/kcheck.py $< $@

IMAGE := out/DP008E22_drum.101

image: $(B)/dm.bin
	@mkdir -p out
	python3 $(K)/tools/mkpayload.py $(B)/dm.bin $(K)/kboot/payload.inc
	$(FW) build $(K)/kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)

host:
	$(MAKE) -C host run

clean:
	rm -rf $(B) $(K)/kboot/payload.inc
	$(MAKE) -C host clean

.PHONY: all image host clean

-include $(OBJ:.o=.d)
