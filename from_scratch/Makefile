# DP-008EX kernel (FreeRTOS + FatFs) and the dual-boot firmware image.
#
#   make            kernel only: build/kernel.bin (+ .elf, .map, size report)
#   make image      out/DP008E22_kernel.101 = stock firmware + kboot + kernel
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
FW      := python3 $(TOP)/fwkit/fw.py
B       := build

INC := -Iinclude/libc -Iinclude -Iconfig -Iport \
       -Ithird_party/freertos/include -Ithird_party/fatfs

CFLAGS := -mcpu=5249 -Os -std=gnu11 -ffreestanding -fno-builtin -nostdinc \
          -isystem $(GCCINC) $(INC) \
          -fno-pic -fno-pie -ffunction-sections -fdata-sections -fno-common \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector \
          -fomit-frame-pointer -Wall -Wextra -Wno-unused-parameter -MMD -MP
ASFLAGS := -mcpu=5249 $(INC) -MMD -MP

SRC_C := src/main.c src/cpu.c src/log.c src/printf.c src/libc.c src/panic.c \
         src/qspi.c src/lcd.c src/gfx.c src/panel.c src/sd.c src/sdhost.c src/usb.c src/fs.c src/ui.c \
         port/port.c \
         third_party/freertos/tasks.c third_party/freertos/queue.c \
         third_party/freertos/list.c third_party/freertos/portable/MemMang/heap_4.c \
         third_party/fatfs/ff.c third_party/fatfs/ffunicode.c
SRC_S := src/start.S port/portasm.S

OBJ := $(patsubst %.c,$(B)/%.o,$(SRC_C)) $(patsubst %.S,$(B)/%.o,$(SRC_S))

# third-party code: keep their warnings out of the way
$(B)/third_party/%.o: CFLAGS += -w

all: $(B)/kernel.bin

$(B)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(B)/kernel.elf: $(OBJ) kernel.ld
	$(LD) -T kernel.ld --gc-sections -nostdlib -Map $(B)/kernel.map -o $@ $(OBJ)
	$(SIZE) $@

$(B)/kernel.bin: $(B)/kernel.elf
	$(OBJCOPY) -O binary $< $@
	@python3 tools/kcheck.py $< $@

# ---- firmware image (dual boot): stock TASCAM firmware + kboot + kernel ----
IMAGE := out/DP008E22_kernel.101

image: $(B)/kernel.bin
	@mkdir -p out
	python3 tools/mkpayload.py $(B)/kernel.bin kboot/payload.inc
	$(FW) build kboot -o $(IMAGE)
	$(FW) verify $(IMAGE)

clean:
	rm -rf $(B) kboot/payload.inc

.PHONY: all image clean

-include $(OBJ:.o=.d)
