/*
 * FreeRTOS port for the Freescale MCF5249 (ColdFire V2 core, old SIM
 * interrupt controller), GCC.
 *
 * Derived from FreeRTOS-Kernel V11.3.3 portable/GCC/ColdFire_V2 (MIT).
 * Differences: the MCF5249 has no INTC "force interrupt" register, so
 *  - portYIELD() from a task is a TRAP #14 that switches immediately;
 *  - the critical nesting count is part of each task's context, so a yield
 *    issued inside a critical section (queue.c does that) is safe;
 *  - a yield requested from an ISR is deferred to the outermost ISR exit
 *    (see portasm.S, PORT_ISR macro).
 */
#ifndef PORTMACRO_H
#define PORTMACRO_H

#ifdef __cplusplus
extern "C" {
#endif

#define portCHAR          char
#define portFLOAT         float
#define portDOUBLE        double
#define portLONG          long
#define portSHORT         short
#define portSTACK_TYPE    uint32_t
#define portBASE_TYPE     long

typedef portSTACK_TYPE   StackType_t;
typedef long             BaseType_t;
typedef unsigned long    UBaseType_t;

#if ( configTICK_TYPE_WIDTH_IN_BITS == TICK_TYPE_WIDTH_16_BITS )
    typedef uint16_t     TickType_t;
    #define portMAX_DELAY    ( TickType_t ) 0xffff
#elif ( configTICK_TYPE_WIDTH_IN_BITS == TICK_TYPE_WIDTH_32_BITS )
    typedef uint32_t     TickType_t;
    #define portMAX_DELAY    ( TickType_t ) ( 0xFFFFFFFFUL )
    #define portTICK_TYPE_IS_ATOMIC    1
#else
    #error configTICK_TYPE_WIDTH_IN_BITS set to unsupported tick type width.
#endif

#define portBYTE_ALIGNMENT    16   /* a malloc on a 16-byte SDRAM line: movem bursts lines (PORTING.md rule 25) */
#define portSTACK_GROWTH      ( -1 )
#define portTICK_PERIOD_MS    ( ( TickType_t ) 1000 / configTICK_RATE_HZ )

uint32_t ulPortSetIPL( uint32_t );
#define portDISABLE_INTERRUPTS()    ulPortSetIPL( configMAX_SYSCALL_INTERRUPT_PRIORITY )
#define portENABLE_INTERRUPTS()     ulPortSetIPL( 0 )

extern void vPortEnterCritical( void );
extern void vPortExitCritical( void );
#define portENTER_CRITICAL()    vPortEnterCritical()
#define portEXIT_CRITICAL()     vPortExitCritical()

#define portSET_INTERRUPT_MASK_FROM_ISR()                     ulPortSetIPL( configMAX_SYSCALL_INTERRUPT_PRIORITY )
#define portCLEAR_INTERRUPT_MASK_FROM_ISR( uxSavedMask )      ulPortSetIPL( uxSavedMask )

#define portNOP()      __asm volatile ( "nop" )

/* Task level yield: immediate context switch through TRAP #14. */
#define portYIELD()    __asm volatile ( "trap #14" ::: "memory" )

/* ISR level yield: noted here, performed when the outermost ISR returns. */
extern volatile uint32_t ulPortYieldPending;
#define portEND_SWITCHING_ISR( xSwitchRequired )   \
    do {                                           \
        if( ( xSwitchRequired ) != pdFALSE )       \
        {                                          \
            traceISR_EXIT_TO_SCHEDULER();          \
            ulPortYieldPending = 1;                \
        }                                          \
        else                                       \
        {                                          \
            traceISR_EXIT();                       \
        }                                          \
    } while( 0 )
#define portYIELD_FROM_ISR( x )    portEND_SWITCHING_ISR( x )

#define portTASK_FUNCTION_PROTO( vFunction, pvParameters )    void vFunction( void * pvParameters ) __attribute__( ( noreturn ) )
#define portTASK_FUNCTION( vFunction, pvParameters )          void vFunction( void * pvParameters )

#define portMEMORY_BARRIER()    __asm volatile ( "" ::: "memory" )

#ifdef __cplusplus
}
#endif

#endif /* PORTMACRO_H */
