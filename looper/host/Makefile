# LOOPER host tests (test_lp.c): the engine and the disk task's scheduler on the PC, with the C models of the EMAC loops,
# a player, a codec and a card simulated in frames.  See README.md.
#   make run        every test (ASan + UBSan)
#   make run V=1    with each scene's figures
TOP    := ../..
DSPLIB := $(TOP)/drum_machine/kernel/dsplib
PLC    := $(TOP)/padloop/core
CFLAGS := -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Ishim -I../core -I../ui -I$(PLC) -I$(DSPLIB) -DMFX_INST=8 \
          -fsanitize=address,undefined -fno-sanitize=shift-base -fno-sanitize-recover=all -DDM_RTSTATS
SRC    := test_lp.c ../core/engine.c ../core/store.c ../core/song.c ../core/sample.c ../core/tune.c ../core/insfx.c ../core/insoff.c $(PLC)/mfx.c \
          $(addprefix $(DSPLIB)/,dsptab.c rstab.c rsdot.c fltemac.c flttab.c dsputil.c)

all: test_lp

test_lp: $(SRC) $(wildcard ../core/*.h $(PLC)/mfx*) Makefile
	$(CC) $(CFLAGS) -o $@ $(SRC) -lm

# (the scenes at the same time, one a process, with the unit's memory and with the least that will do; T=name: only that one)
SCENES := bars take cycle chain replace card memory click tempo stop2 slow mix monitor input seam block view song \
          longest long huge thresh early sample tune random retempo vary swap insert freeze
run: test_lp
	@for b in 185 109; do printf "$$b %s\n" $(or $(T),$(SCENES)); done | xargs -P 8 -n 2 sh -c 'BLOCKS=$$0 ./test_lp $$1 $(if $(V),-v)'
	@echo "host tests: ok"

clean:
	rm -f test_lp

.PHONY: all run clean
