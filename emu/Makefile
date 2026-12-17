# emu: the DP-008EX on the PC (README.md)
CC      ?= gcc
CFLAGS  ?= -O2 -g -Wall -Wextra -Wno-unused-parameter
OUT     := out

all: $(OUT)/slbench $(OUT)/cfrun $(OUT)/dp8 $(OUT)/dspbench

$(OUT)/dspbench: src/dspbench.c src/cf.c src/elf.c src/cf.h src/elf.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ src/dspbench.c src/cf.c src/elf.c

$(OUT)/slbench: src/slbench.c src/cf.c src/elf.c src/cf.h src/elf.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ src/slbench.c src/cf.c src/elf.c

$(OUT)/cfrun: src/cfrun.c src/cf.c src/elf.c src/cf.h src/elf.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ src/cfrun.c src/cf.c src/elf.c

DP8 := src/dp8.c src/cf.c src/elf.c src/fw101.c src/sys.c src/sdcard.c
$(OUT)/dp8: $(DP8) src/cf.h src/elf.h src/fw101.h src/sys.h src/sdcard.h src/unscramble.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -o $@ $(DP8)

clean:
	rm -f $(OUT)/slbench $(OUT)/cfrun $(OUT)/dp8 $(OUT)/dspbench $(OUT)/slnative
.PHONY: all clean
