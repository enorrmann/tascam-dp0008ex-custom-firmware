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

/* (1.61) The interrupt mask inline: a move to SR, its nesting count in SRAM0 (port.c).  Before, each was a call
 * into the SDRAM (ulPortSetIPL, vPortEnterCritical): 495 cycles a critical section on the unit, 14 inline (usbprobe
 * RTBENCH.TXT).  Tasks and the kernel's interrupts run in supervisor mode, trace off: SR = 0x2000 | IPL << 8. */
#define portSR_IPL( n )    ( 0x2000 | ( ( n ) << 8 ) )
uint32_t ulPortSetIPL( uint32_t );                       /* (still there: portasm.S) */
#define portDISABLE_INTERRUPTS() \
    __asm volatile ( "move.w %0,%%sr" :: "i" ( portSR_IPL( configMAX_SYSCALL_INTERRUPT_PRIORITY ) ) : "memory", "cc" )
#define portENABLE_INTERRUPTS() \
    __asm volatile ( "move.w %0,%%sr" :: "i" ( portSR_IPL( 0 ) ) : "memory", "cc" )

extern volatile uint32_t ulCriticalNesting;
extern void vPortEnterCritical( void );
extern void vPortExitCritical( void );
#define portENTER_CRITICAL()                     \
    do {                                         \
        portDISABLE_INTERRUPTS();                \
        ulCriticalNesting++;                     \
    } while( 0 )
#define portEXIT_CRITICAL()                      \
    do {                                         \
        if( --ulCriticalNesting == 0 )           \
            portENABLE_INTERRUPTS();             \
    } while( 0 )

/* from an interrupt (the tick): the whole SR kept and put back */
static inline __attribute__( ( always_inline ) ) uint32_t ulPortMaskFromISR( void )
{
    uint32_t ulSR;
    __asm volatile ( "move.w %%sr,%0\n\tmove.w %1,%%sr"
                     : "=&d" ( ulSR ) : "i" ( portSR_IPL( configMAX_SYSCALL_INTERRUPT_PRIORITY ) ) : "memory", "cc" );
    return ulSR;
}
#define portSET_INTERRUPT_MASK_FROM_ISR()                     ulPortMaskFromISR()
#define portCLEAR_INTERRUPT_MASK_FROM_ISR( uxSavedMask ) \
    __asm volatile ( "move.w %0,%%sr" :: "d" ( uxSavedMask ) : "memory", "cc" )

/* (1.61) The ready priorities as a bitmap (configUSE_PORT_OPTIMISED_TASK_SELECTION): the scheduler took the top
 * one by walking the ready lists down from the last top, one SDRAM read (~24 cycles) a priority.  The V2 core
 * (ISA_A) has no FF1 / CLZ (GCC's __builtin_clz is a libgcc table walk): 8 priorities are 3 compares, in registers. */
#if ( configMAX_PRIORITIES > 8 )
    #error "portGET_HIGHEST_PRIORITY handles 8 priorities"
#endif
#define portRECORD_READY_PRIORITY( uxPriority, uxReadyPriorities )    ( uxReadyPriorities ) |= ( 1UL << ( uxPriority ) )
#define portRESET_READY_PRIORITY( uxPriority, uxReadyPriorities )     ( uxReadyPriorities ) &= ~( 1UL << ( uxPriority ) )
static inline __attribute__( ( always_inline ) ) UBaseType_t uxPortTopBit( UBaseType_t m )
{
    UBaseType_t r = 0;
    if( m > 0x0FUL ) { m >>= 4; r = 4; }
    if( m > 0x03UL ) { m >>= 2; r += 2; }
    if( m > 0x01UL ) { r += 1; }
    return r;
}
#define portGET_HIGHEST_PRIORITY( uxTopPriority, uxReadyPriorities )  uxTopPriority = uxPortTopBit( uxReadyPriorities )

/* (1.61) The tick (PORT_ISR, portasm.S) runs on this stack, not on the interrupted task's: SRAM when the port
 * has room for it (tools/rtsram.py), the SDRAM's .bss otherwise.  Word 0 holds portISR_STACK_MAGIC (audio task). */
#define portISR_STACK_BYTES    512
#define portISR_STACK_MAGIC    0x15C3A11EUL
extern uint32_t ulPortIsrStack[ portISR_STACK_BYTES / 4 ];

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
