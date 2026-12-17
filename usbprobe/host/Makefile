# usbprobe on the PC: sddump (decodes a CAPn.BIN from the card) and the decoder's test (synth: a synthetic start-up)
CC ?= cc
CFLAGS := -O2 -Wall -Wextra -I.. -DNFRAME_SHOW=0xFFFFFFFFu -include stdarg.h

all: sddump synth

sddump: sddump.c ../sddec.c ../sddec.h
	$(CC) $(CFLAGS) -o $@ sddump.c ../sddec.c
synth: synth.c ../sddec.h
	$(CC) $(CFLAGS) -o $@ synth.c

# the decoder must find every frame, in order, with the 400 kHz clock and the CID
run: all
	./synth out.bin
	./sddump out.bin > out.txt
	grep -q "commands in order: 0 8 55 A41 55 A41 55 A41 2 3 9 7 55 A6$$" out.txt
	grep -q "  99... us  -- GPIO1 bit 6 = 1" out.txt
	grep -q "ACMD6  arg 00000002  SET_BUS_WIDTH" out.txt
	grep -q "R2 03534453 55313647 80123456 78013b.. (CID" out.txt
	grep -q "listing stops" out.txt
	grep -q "R6 b3680500" out.txt
	./sddump ../ref/CAP1.BIN > ref.txt
	grep -q "commands in order: 0 8 55 A41 55 A41 55 A41 55 A41 55 A41 2 3 9 7 13 55 A51 6 6$$" ref.txt
	! grep -q "R3 OCR ff" ref.txt
	./sddump ../ref/CAP2.BIN > ref2.txt
	grep -q "commands in order: 0 8 55 A41 55 A41 55 A41 55 A41 55 A? 2 3 9 7 13 55 A51 6 6$$" ref2.txt
	grep -q "clock periods 300-450 kHz" out.txt
	@echo "usbprobe host: ok"

clean:
	rm -f sddump synth out.bin out.txt ref.txt ref2.txt

.PHONY: all run clean
