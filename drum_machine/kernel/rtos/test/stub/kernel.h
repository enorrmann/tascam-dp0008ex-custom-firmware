/* pool_test.c's stand-in for the kernel's header: what mempool.c uses */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#define klog(...)   ((void)0)
#define panic(...)  (printf(__VA_ARGS__), printf("\n"), abort())
