# PC tests of the DP-008EX port (README.md): the port's core at 22.05 kHz with the DSP module (sltest) against
# SLOOP's own host render at 44.1 kHz (tests/hostsim.c of ../../../sloop-fm1, FM1= to point elsewhere).
#   make            the tools
#   make run        every engine's preset 0 and 4: port vs SLOOP (cmp.py)
TOP   := ../..
FXD   := $(TOP)/drum_machine/dsp/fx
FM1   ?= $(TOP)/../sloop-fm1
GEN   := ../build/gen
DSPLIB := $(TOP)/drum_machine/kernel/dsplib
RGEN  := out/refgen

all: sltest chotest out/hostsim

sltest: sltest.c ../port/*.c ../port/*.h ../core/*.c ../core/*.h ../dspfx/sloopfx.c $(GEN)/felucca_tables.h
	$(CC) -O2 -g -w -DFX_HOST -I../port -I../core -I../../drum_machine/kernel/dsplib -I$(GEN) -I$(FXD) -o $@ sltest.c ../dspfx/sloopfx.c -lm

# the chorus on the DSP against the one that ran on the main CPU before kernel 1.58, word for word
chotest: chotest.c ../dspfx/sloopfx.c $(FXD)/fxapi.h $(GEN)/felucca_tables.h
	$(CC) -O2 -g -w -DFX_HOST -I../../drum_machine/kernel/dsplib -I$(GEN) -I$(FXD) -o $@ chotest.c ../dspfx/sloopfx.c

# the sequencer's data through a project file and back (seqtest.c)
seqtest: seqtest.c ../port/*.c ../port/*.h ../core/*.c ../core/*.h $(GEN)/felucca_tables.h
	$(CC) -O2 -g -w -I../port -I../core -I../../drum_machine/kernel/dsplib -I$(GEN) -o $@ seqtest.c -lm
seqcheck: seqtest
	./seqtest save /tmp/seqtest.prj > /tmp/seqtest.a && ./seqtest load /tmp/seqtest.prj > /tmp/seqtest.b && \
	cat /tmp/seqtest.a && cmp -s /tmp/seqtest.a /tmp/seqtest.b && echo "seqcheck: same" || (echo "seqcheck: DIFFER"; cat /tmp/seqtest.b; false)

# the port's core at 44.1 kHz (SLOOP's tables): a difference with SLOOP that stays here is the port's, not the rate's
G44 := out/gen44
$(G44)/felucca_tables.h:
	@mkdir -p $(G44)
	python3 ../tools/gen_tables.py $(G44)/felucca_tables.h
	SLOOP_SMP_BIN=$(G44)/SAMPLES.BIN python3 ../tools/gen_samples.py $(G44)/felucca_samples.h
	python3 ../tools/gen_drumkits.py $(G44)/felucca_drumkits.h
	python3 ../tools/gen_fm6_patches.py $(G44)/felucca_fm6.h
out/sltest44: sltest.c ../port/*.c ../port/*.h ../core/*.c ../core/*.h ../dspfx/sloopfx.c $(G44)/felucca_tables.h
	$(CC) -O2 -g -w -DFX_HOST -DSL_FS=44100u -DSMP_BIN='"$(G44)/SAMPLES.BIN"' -I../port -I../core -I../../drum_machine/kernel/dsplib -I$(G44) -I$(FXD) -o $@ sltest.c ../dspfx/sloopfx.c -lm

$(GEN)/felucca_tables.h:
	$(MAKE) -C .. build/gen/felucca_tables.h build/gen/felucca_samples.h build/gen/felucca_drumkits.h build/gen/felucca_fm6.h

# the reference: SLOOP's hostsim, its tables at 44.1 kHz (the same generators, SLOOP_FS unset)
$(RGEN)/felucca_tables.h:
	@mkdir -p $(RGEN)
	python3 ../tools/gen_tables.py $(RGEN)/felucca_tables.h
	python3 ../tools/gen_samples.py $(RGEN)/felucca_samples.h
	python3 ../tools/gen_drumkits.py $(RGEN)/felucca_drumkits.h
	python3 ../tools/gen_fm6_patches.py $(RGEN)/felucca_fm6.h

# (KIT=k: the drum kit, which hostsim leaves at 0)
out/hostsim.c: $(FM1)/tests/hostsim.c
	@mkdir -p out
	sed -e 's|^    song.master_q12 = 4096;|    song.master_q12 = 4096; if (getenv("KIT")) TDRUM->p[P_E0] = (int16_t)atoi(getenv("KIT"));|' \
	    -e 's|#include "\.\./firmware/src/|#include "|; s|#include "cpu1_host.c"|#include "$(abspath $(FM1))/tests/cpu1_host.c"|' $< > $@
	@grep -q 'getenv("KIT")' $@ || (echo "hostsim.c changed: the KIT patch did not apply"; false)

out/hostsim: out/hostsim.c $(RGEN)/felucca_tables.h
	$(CC) -O2 -w -I$(RGEN) -I$(FM1)/firmware/src -I$(FM1)/tests -o $@ out/hostsim.c -lm -lpthread

# unit benches of one rate-dependent block (README.md): the PHYS string at both rates, the DSP reverb against SLOOP's
out/strt44: strt.c ../core/phys_dsp.c
	@mkdir -p out
	$(CC) -O2 -w -DFS=44100u -I../port -I../core -I$(DSPLIB) -o $@ strt.c -lm
out/strt22: strt.c ../core/phys_dsp.c
	@mkdir -p out
	$(CC) -O2 -w -DFS=22050u -I../port -I../core -I$(DSPLIB) -o $@ strt.c -lm
out/revt: revt.c ../dspfx/sloopfx.c
	@mkdir -p out
	$(CC) -O2 -w -DFX_HOST -I$(FXD) -I../dspfx -I$(DSPLIB) -I$(GEN) -o $@ revt.c -lm
benches: out/strt44 out/strt22 out/revt

run: all
	python3 cmp.py

clean:
	rm -rf sltest out

.PHONY: all run clean
