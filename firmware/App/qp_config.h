/*
 * QP/C configuration (LR5), from templates/qp_config.h of QP/C 8.1.6.
 * QP/C runs on the FreeRTOS kernel of LR4 (ports/freertos): no QV, QK or QXK.
 */
#ifndef QP_CONFIG_H_
#define QP_CONFIG_H_

/* Only the API of the current version, no deprecated names. */
#define QP_API_VERSION 0

/* Priorities 1..9 for the active objects. The port makes the FreeRTOS priority
 * of an AO equal to its QP priority, so configMAX_PRIORITIES must be at least
 * this (FreeRTOSConfig.h has 10). */
#define QF_MAX_ACTIVE 9U

/* Event pools: small, medium and large events. */
#define QF_MAX_EPOOL 3U

/* One tick rate: the FreeRTOS tick, served in vApplicationTickHook. */
#define QF_MAX_TICK_RATE 1U

/* Counter sizes: a 32-bit time event counter covers timeouts longer than
 * 65 s at 1000 Hz; queues and pools stay below 255 entries. */
#define QF_TIMEEVT_CTR_SIZE 4U
#define QF_EQUEUE_CTR_SIZE  1U
#define QF_MPOOL_CTR_SIZE   2U

#endif /* QP_CONFIG_H_ */
