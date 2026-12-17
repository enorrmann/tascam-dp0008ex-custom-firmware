# drumseq host check (README.md): SLOOP's drum track (its own sources, read only) against the module, side by side.
#   make            the tool (out/dseqtest) and the module built for the ColdFire (-Wall -Wextra, no warning)
#   make run        the helpers, 163 free takes, 16 random sessions of 400000 blocks (~10 min of audio each);
#                   SEEDS= BLOCKS= to change
#   make mutate     the check checked: small changes to a copy of the module must all be caught (mutate.sh)
#   make clean
TOP    := ../..
SLOOP  := $(TOP)/sloop
GEN    := $(SLOOP)/build/gen
OUT    := out
SEEDS  ?= 16
BLOCKS ?= 400000
CC     ?= cc
CF     := m68k-linux-gnu-gcc

all: $(OUT)/dseqtest $(OUT)/dseq_cf.o

# SLOOP's compilation unit (port/sloop.c) with three calls watched (ref_hooks.h); every sed must have applied
$(OUT)/ref_sloop.c: $(SLOOP)/port/sloop.c ref_hooks.h Makefile
	@mkdir -p $(OUT)
	sed -e 's|^#include "usb_stub.c"|#define REF_MIDI_PRE\n#include "ref_hooks.h"\n#undef REF_MIDI_PRE\n#include "usb_stub.c"\n#define REF_MIDI\n#include "ref_hooks.h"\n#undef REF_MIDI|' \
	    -e 's|^#include "seq.c"|#define REF_SEQ_PRE\n#include "ref_hooks.h"\n#undef REF_SEQ_PRE\n#include "seq.c"\n#define REF_SEQ_POST\n#include "ref_hooks.h"\n#undef REF_SEQ_POST|' \
	    $< > $@
	echo '#include "ref_api.c"' >> $@
	@test $$(grep -c 'ref_hooks.h' $@) -eq 4 || (echo "sloop/port/sloop.c changed: the hooks did not apply"; rm -f $@; false)

$(GEN)/felucca_tables.h:
	@echo "SLOOP's generated tables are missing: run make in sloop/ once (build/gen)"; false

$(OUT)/ref_sloop.o: $(OUT)/ref_sloop.c ref_api.c ref_ops.h ref_hooks.h $(GEN)/felucca_tables.h $(wildcard $(SLOOP)/core/*.c $(SLOOP)/core/*.h $(SLOOP)/port/*.c $(SLOOP)/port/*.h)
	$(CC) -O1 -g -w -I. -I$(SLOOP)/port -I$(SLOOP)/core -I$(TOP)/drum_machine/kernel/dsplib -I$(GEN) -c -o $@ $<

$(OUT)/dseq.o: ../dseq.c ../dseq.h
	@mkdir -p $(OUT)
	$(CC) -O2 -g -std=c99 -Wall -Wextra -pedantic -c -o $@ $<

$(OUT)/dseqtest: dseqtest.c ref_ops.h ../dseq.h $(OUT)/dseq.o $(OUT)/ref_sloop.o
	$(CC) -O2 -g -std=gnu11 -Wall -Wextra -o $@ dseqtest.c $(OUT)/dseq.o $(OUT)/ref_sloop.o -lm

# the target: the module alone, as a port would build it
$(OUT)/dseq_cf.o: ../dseq.c ../dseq.h
	@mkdir -p $(OUT)
	$(CF) -mcpu=5249 -malign-int -O2 -std=gnu11 -Wall -Wextra -Werror -ffreestanding -c -o $@ $<
	m68k-linux-gnu-size $@

run: all
	$(OUT)/dseqtest $(SEEDS) $(BLOCKS)

mutate: all
	./mutate.sh

clean:
	rm -rf $(OUT)

.PHONY: all run mutate clean
