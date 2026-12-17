# The effects DSP's modules on the PC: each one by blocks against its model (ref/: the module as it was, a frame a
# call), word for word (blktest.c).  make: every module; make blk_reverb && ./blk_reverb 32: one.
FX := ..
DSPLIB := ../../../kernel/dsplib
JT := ../../../../jt4000/dspfx
CFLAGS := -O1 -g -DFX_HOST -Wall -Wno-unused-function -fsanitize=address,undefined
DM := reverb delay revdly granular resonator tapestop
JTM := gatevrb spiral sbgrains
ALL := $(DM) $(JTM)

all: $(patsubst %,blk_%,$(ALL))
run: all
	@for m in $(ALL); do ./blk_$$m || exit 1; done

$(patsubst %,blk_%,$(DM)): blk_%: blktest.c $(FX)/%.c ref/%.c $(wildcard $(FX)/*.h ref/*.h) $(DSPLIB)/cfint.h
	$(CC) $(CFLAGS) -I$(FX) -I$(DSPLIB) -c $(FX)/$*.c -o $@_new.o
	$(CC) $(CFLAGS) -Dfx_module=fx_module_ref -I$(FX) -I$(DSPLIB) -c ref/$*.c -o $@_ref.o
	$(CC) $(CFLAGS) -I$(FX) -o $@ blktest.c $@_new.o $@_ref.o
	rm -f $@_new.o $@_ref.o
$(patsubst %,blk_%,$(JTM)): blk_%: blktest.c $(JT)/%.c ref/%.c $(wildcard $(FX)/*.h ref/*.h $(JT)/*.h) $(DSPLIB)/cfint.h
	$(CC) $(CFLAGS) -I$(JT) -I$(FX) -I$(DSPLIB) -c $(JT)/$*.c -o $@_new.o
	$(CC) $(CFLAGS) -Dfx_module=fx_module_ref -I$(FX) -I$(DSPLIB) -c ref/$*.c -o $@_ref.o
	$(CC) $(CFLAGS) -I$(FX) -o $@ blktest.c $@_new.o $@_ref.o
	rm -f $@_new.o $@_ref.o

clean:
	rm -f blk_* *.o
.PHONY: all run clean
