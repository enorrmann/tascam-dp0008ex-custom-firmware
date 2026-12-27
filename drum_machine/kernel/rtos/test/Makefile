# the scheduler's heap and task hash (heap_test.c), the sample pool's two regions (pool_test.c), on the PC
all: heap_test pool_test
	./heap_test
	./pool_test
heap_test: heap_test.c ../heap.c
	$(CC) -O2 -g -Wall -Wno-unused-function -o $@ heap_test.c
pool_test: pool_test.c ../../src/mempool.c ../../include/mempool.h
	$(CC) -O2 -g -Wall -Istub -I../../include -DPOOL_KERNEL_END=0x75dbb0u -o $@ pool_test.c
clean:
	rm -f heap_test pool_test
.PHONY: all clean
