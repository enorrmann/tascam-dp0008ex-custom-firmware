#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* DP-008EX kernel - FreeRTOS V11.3.3 configuration */

#define configUSE_PREEMPTION                     1
/* (1.61) The kernel's own changes inside third_party/freertos/tasks.c, each marked configDP8_LEAN: the periodic
 * tasks' blocking calls (xTaskDelayUntil, vTaskDelay, ulTaskGenericNotifyTake) in one inline critical section,
 * without vTaskSuspendAll / xTaskResumeAll.  0 = upstream's code. */
#define configDP8_LEAN                           1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION  1    /* (1.61) a bit a priority, the top one by 3 compares (portmacro.h) */
#define configUSE_TICKLESS_IDLE                  0
#define configCPU_CLOCK_HZ                       ( 0 )      /* not used by this port */
#define configTICK_RATE_HZ                       ( 1000 )   /* TIMER1 like stock: ~1 ms */
#define configMAX_PRIORITIES                     ( 8 )
#define configMINIMAL_STACK_SIZE                 ( 256 )    /* words */
#define configMAX_TASK_NAME_LEN                  ( 8 )      /* (1.61) was 12: the TCB 4 bytes smaller; names <= 7 */
#define configTICK_TYPE_WIDTH_IN_BITS            TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD                  1
#define configUSE_TASK_NOTIFICATIONS             1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES    1
#define configUSE_MUTEXES                        1
#define configUSE_RECURSIVE_MUTEXES              0
#define configUSE_COUNTING_SEMAPHORES            0
#define configQUEUE_REGISTRY_SIZE                0
#define configUSE_QUEUE_SETS                     0
/* (1.61) The tick rotates tasks of one priority only in the LOG builds (DM_TEST, DM_RTSTATS): there the CPU log's
 * spin_task shares priority 0 with the idle task.  A release has one task a priority: the tick's check is gone. */
#if defined(DM_TEST) || defined(DM_RTSTATS)
#define configUSE_TIME_SLICING                   1
#else
#define configUSE_TIME_SLICING                   0
#endif
#define configUSE_NEWLIB_REENTRANT               0
#define configENABLE_BACKWARD_COMPATIBILITY      0
#define configNUM_THREAD_LOCAL_STORAGE_POINTERS  0
#define configUSE_MINI_LIST_ITEM                 1
#define configSTACK_DEPTH_TYPE                   uint32_t
#define configMESSAGE_BUFFER_LENGTH_TYPE         size_t
#define configHEAP_CLEAR_MEMORY_ON_FREE          0
#define configUSE_APPLICATION_TASK_TAG           0
#define configUSE_POSIX_ERRNO                    0
#define configENABLE_HEAP_PROTECTOR              0

/* Memory: heap_4 in .bss */
#define configSUPPORT_STATIC_ALLOCATION          1   /* audio task stack in SRAM */
#define configSUPPORT_DYNAMIC_ALLOCATION         1
#define configTOTAL_HEAP_SIZE                    ( ( size_t ) ( 1024 * 1024 ) )
#define configAPPLICATION_ALLOCATED_HEAP         0
#define configSTACK_ALLOCATION_FROM_SEPARATE_HEAP 0

/* Hooks */
#define configUSE_IDLE_HOOK                      0
#define configUSE_TICK_HOOK                      1   /* 1.56: the jog (panel.c scan_jog) */
#define configCHECK_FOR_STACK_OVERFLOW           1
#define configUSE_MALLOC_FAILED_HOOK             1
#define configUSE_DAEMON_TASK_STARTUP_HOOK       0
#define configUSE_SB_COMPLETED_CALLBACK          0

/* Stats */
#if defined(DM_TEST) || defined(DM_RTSTATS)           /* per-task CPU time: test builds (DM_RTSTATS: an app's CPU log) */
#define configGENERATE_RUN_TIME_STATS            1
#else
#define configGENERATE_RUN_TIME_STATS            0
#endif
#if defined(DM_TEST) || defined(DM_RTSTATS)           /* (1.61) uxTaskGetSystemState: the CPU logs only (TCB -8 B) */
#define configUSE_TRACE_FACILITY                 1
#else
#define configUSE_TRACE_FACILITY                 0
#endif
#ifndef __ASSEMBLER__
#include <stdint.h>
uint32_t cpu_us(void);
#endif
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS() do { } while (0)
#define portGET_RUN_TIME_COUNTER_VALUE()         cpu_us()
#define configUSE_STATS_FORMATTING_FUNCTIONS     0

/* Co-routines / software timers / event groups */
#define configUSE_CO_ROUTINES                    0
#define configUSE_TIMERS                         0
#define configUSE_EVENT_GROUPS                   0
#define configUSE_STREAM_BUFFERS                 0

/* Interrupt levels (ColdFire IPL).  ISRs at or below
 * configMAX_SYSCALL_INTERRUPT_PRIORITY may use the FromISR API.
 * The tick runs at level 3. */
#define configKERNEL_INTERRUPT_PRIORITY          3
#define configMAX_SYSCALL_INTERRUPT_PRIORITY     4

/* Assert -> panic screen */
void vAssertCalled( const char * file, int line );
/* (1.61) an assert is a TRAP #15 (2 bytes): the panic shows "assert" and the PC after it (addr2line PC-2). It was
 * a call with the file and the line, ~20 bytes each: FreeRTOS's code 1.7 KB smaller, its hot functions ~10 %. */
#define configASSERT( x )    do { if( ( x ) == 0 ) __asm volatile ( "trap #15" ); } while( 0 )

/* API */
#define INCLUDE_vTaskPrioritySet                 0
#define INCLUDE_uxTaskPriorityGet                0
#define INCLUDE_vTaskDelete                      0
#define INCLUDE_vTaskSuspend                     1
#define INCLUDE_xResumeFromISR                   0
#define INCLUDE_vTaskDelayUntil                  1
#define INCLUDE_vTaskDelay                       1
#define INCLUDE_xTaskGetSchedulerState           1
#define INCLUDE_xTaskGetCurrentTaskHandle        1
#define INCLUDE_uxTaskGetStackHighWaterMark      0
#define INCLUDE_xTaskGetIdleTaskHandle           0
#define INCLUDE_eTaskGetState                    0
#define INCLUDE_xTimerPendFunctionCall           0
#define INCLUDE_xTaskAbortDelay                  0
#define INCLUDE_xTaskGetHandle                   0
#define INCLUDE_xTaskResumeFromISR               0

#endif
