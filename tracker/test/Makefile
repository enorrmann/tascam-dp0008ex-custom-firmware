# PC test of the tracker library, plus a check that the library itself
# links against nothing (no libc): its objects must have no undefined symbols.
T := ..
CFLAGS := -O2 -g -std=c99 -Wall -Wextra -pedantic -I$(T) -fsanitize=address,undefined

run: test_tracker nolibc
	./test_tracker

LIB := $(T)/tracker.c $(T)/trk_play.c $(T)/trk_phrase.c $(T)/trk_chords.c

test_tracker: test_tracker.c $(LIB) $(T)/tracker.h $(T)/trk_phrase.h
	$(CC) $(CFLAGS) -o $@ test_tracker.c $(LIB)

nolibc: $(LIB) $(T)/tracker.h
	$(CC) -O2 -std=c99 -Wall -Wextra -pedantic -ffreestanding -fno-builtin -I$(T) -c $(T)/tracker.c -o tracker.o
	$(CC) -O2 -std=c99 -Wall -Wextra -pedantic -ffreestanding -fno-builtin -I$(T) -c $(T)/trk_play.c -o trk_play.o
	$(CC) -O2 -std=c99 -Wall -Wextra -pedantic -ffreestanding -fno-builtin -I$(T) -c $(T)/trk_phrase.c -o trk_phrase.o
	$(CC) -O2 -std=c99 -Wall -Wextra -pedantic -ffreestanding -fno-builtin -I$(T) -c $(T)/trk_chords.c -o trk_chords.o
	ld -r -o trk_all.o tracker.o trk_play.o trk_phrase.o trk_chords.o
	@u=$$(nm -u trk_all.o); \
	 if [ -n "$$u" ]; then echo "external symbols:"; echo "$$u"; false; else echo "no external symbols"; fi
	rm -f tracker.o trk_play.o trk_phrase.o trk_chords.o trk_all.o

clean:
	rm -f test_tracker *.o
.PHONY: run nolibc clean
