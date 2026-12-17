# drumseq (README.md): SLOOP's drum sequencer as a module.
#   make            out/dseq.o for the DP-008EX's ColdFire (-Wall -Wextra -Werror: no warning), and its size
#   make check      the host check against SLOOP's own code (host/README.md)
#   make clean
CF := m68k-linux-gnu-gcc

out/dseq.o: dseq.c dseq.h
	@mkdir -p out
	$(CF) -mcpu=5249 -malign-int -O2 -std=gnu11 -Wall -Wextra -Werror -ffreestanding -c -o $@ $<
	m68k-linux-gnu-size $@

check:
	$(MAKE) -C host run

clean:
	rm -rf out
	$(MAKE) -C host clean

.PHONY: check clean
