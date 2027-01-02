/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file FreeRTOSConfig.h
 * @brief PARAS - FreeRTOSConfig.h for ZynqMP Cortex-A53 (Xilinx ARM_CA53 port,
 *        EL3)
 *
 * Values follow the Xilinx freertos10_xilinx BSP defaults for psu_cortexa53,
 * sized up for a C++ PVA/CA server. Keep task-level settings in step with
 * the PARAS POSIX build.
 */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include "xparameters.h"

/* ---- Scheduler ---------------------------------------------------------- */
#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
#define configIDLE_SHOULD_YIELD                 1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 0
#define configTICK_RATE_HZ                      ( 1000 )
#define configMAX_PRIORITIES                    ( 32 )
#define configMINIMAL_STACK_SIZE                ( ( unsigned short ) 2048 )   /* words: 16 KB; PARAS server task = x4 */
#define configMAX_TASK_NAME_LEN                 16
#define configUSE_16_BIT_TICKS                  0
#define configTASK_RETURN_ADDRESS               NULL
#define configUSE_TASK_FPU_SUPPORT              2   /* every task gets an FPU context (C++ / doubles) */
#define configSTACK_DEPTH_TYPE                  uint32_t
#define configMESSAGE_BUFFER_LENGTH_TYPE        size_t

/* ---- Memory -------------------------------------------------------------- */
#define configSUPPORT_DYNAMIC_ALLOCATION        1
#define configSUPPORT_STATIC_ALLOCATION         0
#define configTOTAL_HEAP_SIZE                   ( ( size_t ) ( 64 * 1024 * 1024 ) )  /* unused with heap_3 */
#define configUSE_NEWLIB_REENTRANT              1   /* per-task newlib _reent */
/* heap_3: pvPortMalloc() = malloc(), one heap (PARAS_HEAP_SIZE in the linker
 * script) for FreeRTOS, FreeRTOS+TCP and C++ new - as in the POSIX build. */

/* ---- Features --------------------------------------------------------------- */
#define configUSE_MUTEXES                       1
#define configUSE_RECURSIVE_MUTEXES             1
#define configUSE_COUNTING_SEMAPHORES           1
#define configUSE_QUEUE_SETS                    1
#define configUSE_TASK_NOTIFICATIONS            1
#define configUSE_TIMERS                        1
#define configTIMER_TASK_PRIORITY               ( configMAX_PRIORITIES - 1 )
#define configTIMER_QUEUE_LENGTH                32
#define configTIMER_TASK_STACK_DEPTH            ( configMINIMAL_STACK_SIZE * 4 )
#define configUSE_CO_ROUTINES                   0
#define configMAX_CO_ROUTINE_PRIORITIES         2
#define configUSE_TRACE_FACILITY                1
#define configUSE_STATS_FORMATTING_FUNCTIONS    1
#define configGENERATE_RUN_TIME_STATS           0
#define configQUEUE_REGISTRY_SIZE               16
#define configNUM_THREAD_LOCAL_STORAGE_POINTERS 4
#define configUSE_APPLICATION_TASK_TAG          0
#define configUSE_TICKLESS_IDLE                 0
#define configSTREAM_BUFFER                     1
#define configMESSAGE_BUFFER                    1

/* ---- Hooks ------------------------------------------------------------------ */
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0
#define configUSE_MALLOC_FAILED_HOOK            1
#define configUSE_DAEMON_TASK_STARTUP_HOOK      0
#define configCHECK_FOR_STACK_OVERFLOW          2

/* ---- API inclusion --------------------------------------------------------- */
#define INCLUDE_vTaskPrioritySet                1
#define INCLUDE_uxTaskPriorityGet               1
#define INCLUDE_vTaskDelete                     1
#define INCLUDE_vTaskCleanUpResources           0
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_xTaskDelayUntil                 1
#define INCLUDE_vTaskDelay                      1
#define INCLUDE_eTaskGetState                   1
#define INCLUDE_xTimerPendFunctionCall          1
#define INCLUDE_pcTaskGetTaskName               1
#define INCLUDE_xTaskGetSchedulerState          1
#define INCLUDE_xTaskGetCurrentTaskHandle       1
#define INCLUDE_xSemaphoreGetMutexHolder        1
#define INCLUDE_uxTaskGetStackHighWaterMark     1
#define INCLUDE_xTaskAbortDelay                 1
#define INCLUDE_xTaskGetHandle                  1

/* ---- GIC-400 / interrupt priorities (Xilinx CA53 port) ---------------------- */
#define configUNIQUE_INTERRUPT_PRIORITIES               32
#define configMAX_API_CALL_INTERRUPT_PRIORITY           ( 18 )
#define configINTERRUPT_CONTROLLER_DEVICE_ID            XPAR_SCUGIC_SINGLE_DEVICE_ID
#define configINTERRUPT_CONTROLLER_BASE_ADDRESS         XPAR_SCUGIC_0_DIST_BASEADDR
#define configINTERRUPT_CONTROLLER_CPU_INTERFACE_OFFSET ( 0x10000 )
#define portSET_INTERRUPT_MASK_FROM_ISR()               uxPortSetInterruptMask()
#define portCLEAR_INTERRUPT_MASK_FROM_ISR( x )          vPortClearInterruptMask( x )

/* ---- Tick: ARM generic timer (port/tick_generic_timer.c) -------------------- */
void FreeRTOS_SetupTickInterrupt( void );
void FreeRTOS_ClearTickInterrupt( void );
#define configSETUP_TICK_INTERRUPT()    FreeRTOS_SetupTickInterrupt()
#define configCLEAR_TICK_INTERRUPT()    FreeRTOS_ClearTickInterrupt()

/* ---- Assert ------------------------------------------------------------------ */
void vApplicationAssert( const char * pcFile, uint32_t ulLine );
#define configASSERT( x )    if( !( x ) ) vApplicationAssert( __FILE__, __LINE__ )

/* FreeRTOS+TCP 4.x uses this V11 kernel macro; the Xilinx kernel is V10.6.1 */
#ifndef pdTICKS_TO_MS
#define pdTICKS_TO_MS( xTicks )    ( ( TickType_t ) ( ( ( uint64_t ) ( xTicks ) * 1000U ) / configTICK_RATE_HZ ) )
#endif

#endif /* FREERTOS_CONFIG_H */
