# PC tests of the DP-008EX port: the integer engine (core/) and the DSP
# module (dspfx/echofx.c) against the FM-1's float engine, the reference
# (../../../echofield-fm1, FM1= to point elsewhere).  See README.md.
#   make            the tools
#   make run        every factory preset, port vs reference (allpresets.py)
TOP    := ../..
DSPLIB := $(TOP)/drum_machine/kernel/dsplib
FXD    := $(TOP)/drum_machine/dsp/fx
FM1    ?= $(TOP)/../echofield-fm1/app/dsp
CFLAGS := -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -I../core -I$(DSPLIB) -I$(FXD) \
          -fsanitize=address,undefined -fno-sanitize=shift-base
ifdef SR
CFLAGS += -DEF_SR_HZ=$(SR)                 # make -B SR=44100: the engine at the FM-1's rate
endif
SRC    := test_ef.c ../core/engine.c ../core/params.c ../dspfx/echofx.c \
          $(DSPLIB)/fltemac.c $(DSPLIB)/flttab.c $(DSPLIB)/dsptab.c $(DSPLIB)/dsputil.c

all: test_ef ref_render hrtest modtest blktest tapetest intest

# the port: engine + DSP module through a model of the DSP runtime and the kernel's mix
test_ef: $(SRC) ../core/*.h common.h
	$(CC) $(CFLAGS) -DFX_HOST -o $@ $(SRC) -lm

# the tape stage alone: a sine, its wow / flutter in cents, its level, the wear's dips
tapetest: tapetest.c ../core/engine.c ../core/params.c ../core/*.h common.h
	$(CC) $(CFLAGS) -DFX_HOST -o $@ tapetest.c ../core/params.c \
	    $(DSPLIB)/fltemac.c $(DSPLIB)/flttab.c $(DSPLIB)/dsptab.c $(DSPLIB)/dsputil.c -lm

# the input into the chain (ef_in_mix) under the kernel's timing: its lag, frames out of step, the measure, the fades
intest: intest.c ../core/engine.c ../core/params.c ../core/*.h common.h
	$(CC) $(CFLAGS) -DFX_HOST -o $@ intest.c ../core/params.c \
	    $(DSPLIB)/fltemac.c $(DSPLIB)/flttab.c $(DSPLIB)/dsptab.c $(DSPLIB)/dsputil.c -lm

# the reference: the FM-1 engine, instrumented (the wet's and the send's energy, EF_WET / EF_DUMP)
out/ref_engine.c: $(FM1)/engine.c
	@mkdir -p out
	sed -e 's|^    out\[2\] = wl \* rev_wet;|    out[2] = wl * rev_wet; ref_wet_e += (double)(wl * rev_wet) * (wl * rev_wet) * (1.6f * sm[P_LEVEL] * sm[P_LEVEL]) * (1.6f * sm[P_LEVEL] * sm[P_LEVEL]); ref_send_e += (double)il * il; if (ref_dump) { float d2[2] = {il, ir}; fwrite(d2, 4, 2, ref_dump); }|' \
	    -e '1i #include <stdio.h>\nstatic double ref_wet_e, ref_send_e; static FILE *ref_dump;' $< > $@
	@grep -q ref_wet_e $@ || (echo "FM-1 engine.c changed: the instrumentation did not apply"; false)

ref_render: ref_render.c common.h out/ref_engine.c
	$(CC) -O2 -g -Wall -Wno-unused-parameter -Ishim -I$(FM1) -o $@ ref_render.c -lm

# the FM-1's half_rate (echo, reverb, shimmer) against the DSP module, sample by sample
out/hr_ref.inc: $(FM1)/engine.c
	@mkdir -p out
	awk '/^#define SHIM_DC_R/ {on = 1} on {print} on && /^}/ {exit}' $< > $@

hrtest: hrtest.c common.h out/hr_ref.inc ../dspfx/echofx.c
	$(CC) -O1 -g -DFX_HOST -I$(FXD) -I$(DSPLIB) -o $@ hrtest.c ../dspfx/echofx.c -lm

modtest: modtest.c common.h ../dspfx/echofx.c
	$(CC) -O1 -g -DFX_HOST -I$(FXD) -I$(DSPLIB) -o $@ modtest.c ../dspfx/echofx.c -lm

# the module by blocks against its frame by frame model, word by word
blktest: blktest.c common.h echofx_ref.c ../dspfx/echofx.c $(FXD)/fxapi.h
	$(CC) $(CFLAGS) -DFX_HOST -o $@ blktest.c echofx_ref.c ../dspfx/echofx.c -lm

run: all
	./blktest
	./allpresets.py play 8
	./allpresets.py punch 8
	./hrtest
	./intest
	./intest jit=20 stall=600 loss=100 toggle=1
	./intest pre=1 ch=1

clean:
	rm -rf test_ef ref_render hrtest modtest blktest tapetest intest out
.PHONY: all run clean
