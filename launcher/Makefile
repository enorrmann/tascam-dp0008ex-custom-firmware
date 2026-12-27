# LAUNCHER: the firmware that stays in the flash and starts the programs in the card's /APPS (README.md).
#
#   make            build/la.bin
#   make image      out/launcher.101 = stock firmware + kboot + this kernel app (one build: the program opened decides the log)
#   make emu        the launcher on the emulated unit with every port's out/*.dpa (tools/emu.py)
#   make clean
#
# The drum machine's kernel (../drum_machine/kernel) without its audio (SYS_NO_AUDIO): the program must find the codec
# and the DSP as the stock firmware's start left them.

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
IMAGE   ?= out/launcher.101
K       := $(DM)/kernel
JT      := $(TOP)/jt4000

INC := -I$(K)/include/libc -I$(K)/include -I$(K)/config -I$(K)/rtos \
       -I$(K)/third_party/fatfs -I$(K)/dsplib -I$(DM)/dsp/fx -I.

CFLAGS := -mcpu=5249 -malign-int -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc -Wa,-I$(K)/dsplib \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
CFLAGS += -DSYS_NO_AUDIO                # (k2.4) no audio_init: no codec, no DSP, no audio DMA
CFLAGS += -DAUDIO_FULL_ONLY
ASFLAGS := -mcpu=5249 $(INC) -Wa,-I$(K)/dsplib -MMD -MP
ASDEFS = $(filter -D%,$(CFLAGS))
# Its log is always kept in RAM (there is no sound to disturb): what it opens says if it goes to the card (app.c)

# ---- kernel (shared with the drum machine) + chain.c, the start of a program ----
KERNEL_C := main.c cpu.c log.c printf.c libc.c dmacopy.c panic.c qspi.c lcd.c gfx.c panel.c \
            sd.c sdhost.c usb.c fs.c mempool.c audio.c dsp.c dspfx.c uikit.c sys.c dsplib_init.c chain.c
DSPLIB_C := fltemac.c flttab.c dsptab.c dsputil.c
KSRC_C := $(addprefix $(K)/src/,$(KERNEL_C)) $(K)/rtos/rt.c $(K)/rtos/heap.c \
          $(K)/third_party/fatfs/ff.c $(K)/third_party/fatfs/ffunicode.c \
          $(addprefix $(K)/dsplib/,$(DSPLIB_C))
KSRC_S := $(K)/src/start.S $(K)/rtos/rt_cf.S $(K)/dsplib/fltemac_cf.S
OBJ  := $(patsubst $(K)/%.c,$(B)/k/%.o,$(KSRC_C)) $(patsubst $(K)/%.S,$(B)/k/%.o,$(KSRC_S)) $(B)/app.o

all: $(B)/la.bin

# the objects follow the flags
FLAGS := $(CFLAGS)
$(shell mkdir -p $(B); echo '$(FLAGS)' | cmp -s - $(B)/flags.txt || echo '$(FLAGS)' > $(B)/flags.txt)
$(OBJ): $(B)/flags.txt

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

$(B)/la.elf: $(OBJ) $(K)/kernel.ld $(K)/tools/rtsram.py
	python3 $(K)/tools/rtsram.py $(OBJCOPY) -- $(LD) -T $(K)/kernel.ld --gc-sections -nostdlib -Map $(B)/la.map -o $@ $(OBJ)
	$(SIZE) $@

$(B)/la.bin: $(B)/la.elf
	$(OBJCOPY) -O binary $< $@
	@python3 $(K)/tools/kcheck.py $< $@

# kboot (the dual boot): the JT-4000's, its payload LZ4-compressed; the key check is the kernel's
image: $(B)/la.bin
	@mkdir -p out $(B)/kboot
	cp $(JT)/kboot/kboot.S $(JT)/kboot/patch.toml $(JT)/kboot/unlz.c $(K)/kboot/keyscan.c $(B)/kboot/
	python3 $(JT)/tools/mkpayload_lz.py $(B)/la.bin $(B)/kboot/payload.inc
	$(FW) build $(B)/kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)

emu:
	tools/emu.py

clean:
	rm -rf build

.PHONY: all image emu clean

-include $(OBJ:.o=.d)
