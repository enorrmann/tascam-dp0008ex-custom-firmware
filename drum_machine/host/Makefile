# Host build of the drum machine core (engine, sequencer, files) + tests.
CORE := ../app/core
DSPLIB := ../kernel/dsplib
TRK := ../../tracker
CFLAGS := -O2 -g -Wall -Wextra -Wno-unused-parameter -I$(CORE) -I$(DSPLIB) -I$(TRK) -fsanitize=address,undefined
SRC := test_dm.c io_host.c $(CORE)/util.c $(CORE)/wav.c $(CORE)/smplib.c $(CORE)/sstream.c $(CORE)/wavconv.c $(DSPLIB)/rstab.c $(DSPLIB)/rsdot.c $(CORE)/engine.c $(CORE)/wavetable.c $(CORE)/freeze.c $(CORE)/wttab.c $(DSPLIB)/flttab.c \
       $(CORE)/ini.c $(CORE)/files.c $(CORE)/patfile.c $(CORE)/midifile.c $(DSPLIB)/fltemac.c $(CORE)/tables.c \
       $(TRK)/tracker.c $(TRK)/trk_play.c $(TRK)/trk_phrase.c $(TRK)/trk_chords.c

test_dm: $(SRC) $(wildcard $(CORE)/*.h) $(wildcard $(TRK)/*.h)
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

run: test_dm
	./test_dm

clean:
	rm -rf test_dm test_mixspan_cf sdroot out
.PHONY: run clean

# EMAC voice loops vs the C reference, ColdFire build run under qemu-m68k
CFCC := m68k-linux-gnu-gcc
cf: test_mixspan_cf
	qemu-m68k -cpu cfv4e ./test_mixspan_cf

test_mixspan_cf: test_mixspan.c $(DSPLIB)/mixspan_cf.S $(DSPLIB)/mixspan_check.c $(DSPLIB)/mixspan.h
	$(CFCC) -mcpu=5249 -malign-int -O2 -static -nostdlib -ffreestanding -fno-pic -I$(CORE) \
	    -o $@ test_mixspan.c $(DSPLIB)/mixspan_check.c $(DSPLIB)/mixspan_cf.S

.PHONY: cf
