# Host build of the JT-4000 core + kernel dsplib (C models): tests and WAV renders.
CORE := ../core
DSPLIB := ../../drum_machine/kernel/dsplib
CFLAGS := -O2 -g -Wall -Wextra -Wno-unused-parameter -I$(CORE) -I$(DSPLIB) -fsanitize=address,undefined
SRC := test_jt.c $(CORE)/patch.c $(CORE)/factory.c $(CORE)/synth.c $(CORE)/player.c \
       $(DSPLIB)/fltemac.c $(DSPLIB)/flttab.c $(DSPLIB)/dsptab.c $(DSPLIB)/dsputil.c

test_jt: $(SRC) $(wildcard $(CORE)/*.h) $(DSPLIB)/dsplib.h
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

run: test_jt
	mkdir -p out
	./test_jt

clean:
	rm -rf test_jt test_trance test_xdsp test_acid test_acid2 test_sbgrains out
.PHONY: run clean

# TRANCE port vs. the SDK's float original
TRSRC := test_trance.c ../eng/trance.c sdkshim/dsp_host.c sdkshim/xeng_guard.c \
         $(DSPLIB)/fltemac.c $(DSPLIB)/flttab.c $(DSPLIB)/dsptab.c $(DSPLIB)/dsputil.c
test_trance: $(TRSRC) ../eng/xeng.h ../eng/trance_riffs.h
	$(CC) -O2 -g -Wall -Wno-unused-parameter -Wno-unused-function -DJT_HOST -Isdkshim -I../engines/sdk/include \
	  -I../engines/sdk/examples/trance -I$(DSPLIB) -I../eng -fsanitize=address,undefined -o $@ $(TRSRC) -lm

trance: test_trance
	mkdir -p out
	./test_trance
.PHONY: trance

# eng/xdsp (the SDK's dsp.c in fixed point) block by block, and the ports on it
XLIB := sdkshim/dsp_host.c ../eng/xdsp.c $(DSPLIB)/fltemac.c $(DSPLIB)/flttab.c $(DSPLIB)/dsptab.c $(DSPLIB)/dsputil.c
XFLAGS := -O1 -g -DJT_HOST -Isdkshim -I../engines/sdk/include -I../eng -I. -I$(DSPLIB) -fsanitize=address,undefined
test_xdsp: test_xdsp.c $(XLIB) ../eng/xdsp.h
	$(CC) $(XFLAGS) -o $@ test_xdsp.c $(XLIB) -lm
test_acid: test_acid.c ../eng/acid.c ../eng/xhost.c ../eng/xport.c ../eng/xhost.h $(XLIB) ../eng/xdsp.h ../engines/sdk/examples/acid/main.c
	$(CC) $(XFLAGS) -o $@ test_acid.c ../eng/acid.c ../eng/xhost.c ../eng/xport.c $(XLIB) -lm
test_acid2: test_acid2.c ../eng/acid2.c ../eng/xhost.c ../eng/xport.c ../eng/xhost.h $(XLIB) ../eng/xdsp.h
	$(CC) $(XFLAGS) -o $@ test_acid2.c ../eng/acid2.c ../eng/xhost.c ../eng/xport.c $(XLIB) -lm
# SOUNDBOX's grains on the DSP (dspfx/sbgrains.c) against xd_grains_next, word for word
FXD := ../../drum_machine/dsp/fx
test_sbgrains: test_sbgrains.c ../dspfx/sbgrains.c $(XLIB) ../eng/xdsp.h $(FXD)/rev_core.h $(FXD)/dly_core.h $(DSPLIB)/cfint.h
	$(CC) -O1 -g -DFX_HOST -I$(FXD) -I$(DSPLIB) -fsanitize=address,undefined -c ../dspfx/sbgrains.c -o sbgrains_host.o
	$(CC) $(XFLAGS) -I$(FXD) -o $@ test_sbgrains.c sbgrains_host.o $(XLIB) -lm
	rm -f sbgrains_host.o
ports: test_xdsp test_acid test_acid2
	mkdir -p out
	./test_xdsp
	./test_acid
	./test_acid2
.PHONY: ports
