# PADLOOP host tests (test_pl.c): the engine (streamed voices included), the sequencer's editing, the sample tools,
# the WAV import and writers on the PC, with the C models of the EMAC loops.  See README.md.
#   make            the test program
#   make run        every test (ASan + UBSan); golden renders in out/
#   make SR=44100   the engine at 44.1 kHz (every rate constant comes from PL_SR)
TOP    := ../..
DSPLIB := $(TOP)/drum_machine/kernel/dsplib
CFLAGS := -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Ishim -I../core -I../ui -I$(DSPLIB) \
          -fsanitize=address,undefined -fno-sanitize=shift-base -DDM_RTSTATS
ifdef SR
CFLAGS += -DPL_SR_HZ=$(SR)
endif
SRC    := test_pl.c ../core/engine.c ../core/strm.c ../core/mfx.c ../core/mfxcf.c ../core/seq.c ../core/smp.c $(DSPLIB)/rsdot.c \
          ../core/plcheck.c ../ui/wav.c ../ui/wout.c shim/ff_host.c shim/sfile_host.c $(DSPLIB)/rstab.c \
          $(DSPLIB)/fltemac.c $(DSPLIB)/flttab.c $(DSPLIB)/dsptab.c $(DSPLIB)/dsputil.c

all: test_pl

test_pl: $(SRC) ../core/*.h ../ui/wav.h ../ui/sfile.h shim/*.h
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

run: test_pl
	./test_pl

# The block's size must not be heard: the "blk" scene rendered at the engine's block and at 32 frames (the size
# before kernel 2.2), the two renders compared (blkcmp.py: the most a sample differs)
blkcheck: test_pl
	$(CC) $(CFLAGS) -DPL_BLK=32u -o test_pl_b32 $(SRC) -lm
	ASAN_OPTIONS=detect_leaks=0 ./test_pl blk
	ASAN_OPTIONS=detect_leaks=0 ./test_pl_b32 blk
	python3 blkcmp.py out 32

clean:
	rm -rf test_pl test_pl_b32 out

.PHONY: all run clean blkcheck
