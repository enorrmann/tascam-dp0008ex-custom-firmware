/*
 * FreeRTOS port for the MCF5249 (see portmacro.h).
 * Derived from FreeRTOS-Kernel V11.3.3 portable/GCC/ColdFire_V2 (MIT).
 *
 * Stack frame of a task that is not running (lowest address first):
 *     ulCriticalNesting
 *     d0 d1 d2 d3 d4 d5 d6 d7 a0 a1 a2 a3 a4 a5 a6      (60 bytes)
 *     format/vector/SR (32 bit)                          \ exception
 *     PC                                                 / frame (rte)
 */
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "porttask.h"

#define portINITIAL_FORMAT_VECTOR      ( ( StackType_t ) 0x4000 )
#define portINITIAL_STATUS_REGISTER    ( ( StackType_t ) 0x2000 )   /* supervisor, IPL 0 */

/* Saved/restored with every context (portasm.S). Non-zero before the
 * scheduler starts so that critical sections do not enable interrupts.
 * (1.61) Every critical section (inline, portmacro.h), every interrupt entry
 * and every switch reads and writes them: tools/rtsram.py moves them to SRAM
 * first, when the port has room. */
volatile uint32_t ulCriticalNesting = 0x9999UL;
volatile uint32_t ulPortYieldPending = 0;
volatile uint32_t ulPortInterruptNesting = 0;

/* (1.61) the tick's stack (portasm.S PORT_ISR): 16-aligned for its movem lines when it stays in the SDRAM */
uint32_t ulPortIsrStack[ portISR_STACK_BYTES / 4 ] __attribute__( ( section( ".bss.a16.ulPortIsrStack" ), aligned( 16 ) ) );
_Static_assert( portISR_STACK_BYTES == 512, "portasm.S PORT_ISR: the slot at +496" );

TaskHandle_t xPortTaskCreate( TaskFunction_t pxCode, const char * pcName, uint32_t ulWords, void * pvParameters,
                              UBaseType_t uxPriority, StaticTask_t * pxTCB )
{
    StackType_t * pxStack = pvPortMalloc( ulWords * sizeof( StackType_t ) );

    if( pxStack == NULL )
    {
        return NULL;
    }
    return xTaskCreateStatic( pxCode, pcName, ulWords, pvParameters, uxPriority, pxStack, pxTCB );
}

StackType_t * pxPortInitialiseStack( StackType_t * pxTopOfStack,
                                     TaskFunction_t pxCode,
                                     void * pvParameters )
{
    *pxTopOfStack = ( StackType_t ) pvParameters;
    pxTopOfStack--;
    *pxTopOfStack = ( StackType_t ) 0xDEADBEEF;          /* return address */
    pxTopOfStack--;
    *pxTopOfStack = ( StackType_t ) pxCode;              /* PC */
    pxTopOfStack--;
    *pxTopOfStack = ( portINITIAL_FORMAT_VECTOR << 16UL ) | portINITIAL_STATUS_REGISTER;
    pxTopOfStack--;
    *pxTopOfStack = ( StackType_t ) 0;                   /* a6 (frame pointer) */
    pxTopOfStack -= 14;                                  /* a5 .. d0 */
    pxTopOfStack--;
    *pxTopOfStack = ( StackType_t ) 0;                   /* ulCriticalNesting */
    pxTopOfStack -= 8;                                   /* EMAC: MACSR, ACC0-3, ACCext01/23, MASK */
    {
        int i;
        for( i = 0; i < 8; i++ ) pxTopOfStack[ i ] = 0;
    }
    return pxTopOfStack;
}

extern void vPortStartFirstTask( void );

void vPortTickHandler( void )
{
    UBaseType_t uxSaved;

    TER1 = TER_REF;                     /* acknowledge the reference event */
    uxSaved = portSET_INTERRUPT_MASK_FROM_ISR();
    if( xTaskIncrementTick() != pdFALSE )
    {
        ulPortYieldPending = 1;
    }
    portCLEAR_INTERRUPT_MASK_FROM_ISR( uxSaved );
}

BaseType_t xPortStartScheduler( void )
{
    /* TIMER1: same setup as the stock RTOS tick (FUN_00052ce8). */
    TMR1 = 0;                           /* stop + reset */
    TCN1 = 0;
    TRR1 = TICK_TRR;
    TER1 = TER_REF | TER_CAP;
    ICR( 2 ) = ICR_AVEC | ICR_IL( TICK_IRQ_LEVEL ) | ICR_IP( 0 );
    TMR1 = TICK_TMR;
    IMR &= ~IMR_TIMER1;

    {
        uint32_t i;

        for( i = 1; i < portISR_STACK_BYTES / 4 - 4; i++ )
        {
            ulPortIsrStack[ i ] = 0xa5a5a5a5UL;    /* kernel_stacks() (audio.c): its deepest use */
        }
    }
    ulPortIsrStack[ 0 ] = portISR_STACK_MAGIC;
    ulCriticalNesting = 0UL;
    vPortStartFirstTask();
    return pdFALSE;
}

void vPortEndScheduler( void )
{
}

/* (the macros are inline since 1.61: these for a caller that wants a function) */
void vPortEnterCritical( void )
{
    portENTER_CRITICAL();
}

void vPortExitCritical( void )
{
    portEXIT_CRITICAL();
}
