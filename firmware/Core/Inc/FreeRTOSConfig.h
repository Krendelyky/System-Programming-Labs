/*
 * FreeRTOS configuration (LR4). Kernel V11.3.3, port GCC/ARM_CM4F, heap_4.
 * Values that differ from the kernel defaults say why; the reasons are also in
 * docs/rtos-design.md (kernel configuration).
 */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include <stdint.h>

extern uint32_t SystemCoreClock;
/* Platform/board.c: microseconds from the DWT cycle counter, 64 bits. */
uint64_t board_micros(void);
/* Platform/rtos_hooks.c: prints file and line, then stops. */
void rtos_assert_failed(const char *file, int line);

/* ------------------------------------------------------------- scheduler */
#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 1 /* CLZ: O(1) choice of the task */
#define configUSE_TICKLESS_IDLE                 0
#define configCPU_CLOCK_HZ                      (SystemCoreClock)
#ifndef configTICK_RATE_HZ
#define configTICK_RATE_HZ                      1000 /* 1 ms, as the periods of LR3 */
#endif
#define configMAX_PRIORITIES                    10 /* LR5: not less than QF_MAX_ACTIVE (9) */
#define configMINIMAL_STACK_SIZE                128 /* words: idle task */
#define configMAX_TASK_NAME_LEN                 12
#define configTICK_TYPE_WIDTH_IN_BITS           TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD                 1

/* ---------------------------------------------------------------- memory */
#define configSUPPORT_DYNAMIC_ALLOCATION        1
#define configSUPPORT_STATIC_ALLOCATION         1 /* LR5: QActive_start() creates AO tasks statically */
/* LR5: the kernel keeps the idle and timer task memory itself. */
#define configKERNEL_PROVIDED_STATIC_MEMORY     1
/* LR4: the task stacks of docs/rtos-design.md took 15 872 B, the start task
 * another 6 KB, and every task a TCB with its newlib state (peak 37 744 B, 40 KB).
 * LR5 step 8: the AO tasks, their queues and the idle task are static and there
 * is no start task or timer task, so in the product only the swprobe task of
 * swcost (Platform/metrics.c: 128-word stack and its TCB) comes from the heap.
 * 4 KB is a first size for it; check HEAP min_ever_free (mem) on the board. */
#ifdef EXPERIMENT
/* The experiment tasks (Platform/experiments.c) are created during the start, while
 * the start task still holds its 6 KB: the three inversion tasks found only
 * 408 B left with 40 KB and stopped the start. The product keeps 40 KB. */
#define configTOTAL_HEAP_SIZE                   (44U * 1024U)
#else
#define configTOTAL_HEAP_SIZE                   (4U * 1024U)
#endif
#define configAPPLICATION_ALLOCATED_HEAP        0
/* snprintf runs in several tasks: each gets its own newlib state (errno etc.). */
#define configUSE_NEWLIB_REENTRANT              1

/* ---------------------------------------------------- objects in use */
#define configUSE_MUTEXES                       1
#define configUSE_RECURSIVE_MUTEXES             1
#define configUSE_COUNTING_SEMAPHORES           1
#define configUSE_TASK_NOTIFICATIONS            1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES   1
#define configUSE_QUEUE_SETS                    0
#define configQUEUE_REGISTRY_SIZE               0
#define configUSE_EVENT_GROUPS                  1
#define configUSE_STREAM_BUFFERS                1
/* LR5 step 8: no software timers (the "Tmr Svc" task was never used; the
 * periods are QP time events), so the timer task and its stack are gone. */
#define configUSE_TIMERS                        0

/* ------------------------------------------- hooks and diagnostics */
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     1 /* keeps board_micros() past the CYCCNT wrap */
#define configUSE_MALLOC_FAILED_HOOK            1
#define configCHECK_FOR_STACK_OVERFLOW          2 /* pattern check on every switch */
#define configRECORD_STACK_HIGH_ADDRESS         1
#define configUSE_TRACE_FACILITY                1 /* uxTaskGetSystemState for TASK/STACK lines */
#define configUSE_STATS_FORMATTING_FUNCTIONS    1
#define configGENERATE_RUN_TIME_STATS           1
/* Run time in microseconds, 64 bits: no 51 s wrap as with raw CYCCNT. */
#define configRUN_TIME_COUNTER_TYPE             uint64_t
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS() /* DWT is started in board_init() */
#define portGET_RUN_TIME_COUNTER_VALUE()        board_micros()
/* LR4: every switch goes to the trace and the switch counter. The macro is
 * expanded inside tasks.c, where pxCurrentTCB is known. */
void os_trace_switched_in(uint32_t task_number, uint32_t priority);
#define traceTASK_SWITCHED_IN() \
    os_trace_switched_in((uint32_t)pxCurrentTCB->uxTCBNumber, (uint32_t)pxCurrentTCB->uxPriority)

/* LR5: the deepest fill of the AO queues for QSTAT (Platform/os_freertos.c).
 * Called when a task takes an event, with the count still in the queue: the
 * count only grows while the AO task is not running, so the largest value seen
 * here is the deepest fill. */
void os_trace_queue_rx(void *queue, uint32_t waiting);
#define traceQUEUE_RECEIVE(pxQueue) \
    os_trace_queue_rx((void *)(pxQueue), (uint32_t)(pxQueue)->uxMessagesWaiting)

#define configASSERT(x)                                                                            \
    do {                                                                                           \
        if ((x) == 0) {                                                                            \
            rtos_assert_failed(__FILE__, __LINE__);                                                \
        }                                                                                          \
    } while (0)

/* ----------------------------------------------- interrupt priorities */
/* STM32F4: 4 priority bits, group 4 (all bits preemption, no subpriority). */
#define configPRIO_BITS                              4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY      15
/* Interrupts at 5..15 may call ...FromISR(); 0..4 must not touch the kernel. */
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 5
#define configKERNEL_INTERRUPT_PRIORITY                                                            \
    (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY                                                       \
    (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))

/* The port's handlers take the CMSIS names: stm32f4xx_it.c no longer has them. */
#define vPortSVCHandler    SVC_Handler
#define xPortPendSVHandler PendSV_Handler
/* SysTick_Handler is in Platform/os_freertos.c: it times xPortSysTickHandler. */

/* ------------------------------------------------------ API included */
#define INCLUDE_vTaskPrioritySet             1
#define INCLUDE_uxTaskPriorityGet            1
#define INCLUDE_vTaskDelete                  1 /* the start task ends */
#define INCLUDE_vTaskSuspend                 1
#define INCLUDE_xTaskDelayUntil              1
#define INCLUDE_vTaskDelay                   1
#define INCLUDE_xTaskGetSchedulerState       1
#define INCLUDE_xTaskGetCurrentTaskHandle    1
#define INCLUDE_uxTaskGetStackHighWaterMark  1
#define INCLUDE_xTaskGetIdleTaskHandle       1
#define INCLUDE_eTaskGetState                1

#endif /* FREERTOS_CONFIG_H */
