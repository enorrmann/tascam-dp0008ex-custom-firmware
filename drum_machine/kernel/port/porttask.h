/* (1.61) Kernel tasks with their TCB in a variable of the caller's (tools/rtsram.py moves it to SRAM when the port
 * has room: the scheduler reads and writes a TCB on every switch) and their stack from the heap, as xTaskCreate. */
#ifndef PORTTASK_H
#define PORTTASK_H
#include "FreeRTOS.h"
#include "task.h"

TaskHandle_t xPortTaskCreate( TaskFunction_t pxCode, const char * pcName, uint32_t ulWords, void * pvParameters,
                              UBaseType_t uxPriority, StaticTask_t * pxTCB );
#endif
