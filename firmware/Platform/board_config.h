/**
 * @file    board_config.h
 * @brief   THE single place that knows pins and HAL handles of the LR2 stand.
 *
 * Included ONLY by .c files in Platform/. Pin names come from CubeMX user labels
 * (firmware.ioc -> Core/Inc/main.h), so re-generating code keeps this file valid.
 * Every line here must match a row in docs/pinout.md.
 */
#ifndef PLATFORM_BOARD_CONFIG_H
#define PLATFORM_BOARD_CONFIG_H

#include "main.h"   /* CubeMX labels: FLASH_CS_Pin, CAM_*_Pin, HAL types */

/* ---------------------------------------------------- peripheral handles */
extern I2C_HandleTypeDef  hi2c1;   /* PB8 SCL / PB9 SDA, AF4, 100 kHz        */
extern SPI_HandleTypeDef  hspi2;   /* PB13 SCK / PB14 MISO / PB15 MOSI, AF5  */
extern UART_HandleTypeDef huart2;  /* PA2 TX / PA3 RX, AF7, ST-LINK VCP      */

#define BOARD_I2C_SENSORS      (&hi2c1)
#define BOARD_SPI_FLASH        (&hspi2)
#define BOARD_CONSOLE_UART     (&huart2)
/* The I2C1 pins as plain GPIO, to free a bus a slave is holding. */
#define BOARD_I2C_PORT            GPIOB
#define BOARD_I2C_SCL_PIN         GPIO_PIN_8
#define BOARD_I2C_SDA_PIN         GPIO_PIN_9
#define BOARD_I2C_PORT_CLK_ENABLE() __HAL_RCC_GPIOB_CLK_ENABLE()
#define BOARD_I2C_HALF_BIT_US     5u /* 100 kHz */

/*
 * Interrupt priorities with FreeRTOS (LR4), group 4: 0 is the highest.
 *   0..4  may not call the kernel (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY
 *         is 5); none is used.
 *   5     console receive: will hand bytes to a task with ...FromISR().
 *   6     button B1: will notify its task with ...FromISR().
 *   15    HAL tick (TIM11, TICK_INT_PRIORITY), kernel tick and PendSV.
 * board.c checks the first two against FreeRTOSConfig.h at compile time.
 */

/* Receive and transmit interrupt of the console. Not enabled in CubeMX: board.c owns it. */
#define BOARD_CONSOLE_IRQn        USART2_IRQn
#define BOARD_CONSOLE_IRQHandler  USART2_IRQHandler
#define BOARD_CONSOLE_IRQ_PRIORITY 5u
#define BOARD_CONSOLE_TX_SIZE     1024u /* LR5 transmit buffer, power of two */

/* --------------------------------------------------------------- timeouts */
#define BOARD_I2C_TIMEOUT_MS   20u
#define BOARD_SPI_TIMEOUT_MS   20u

/* ---------------------------------------------------------- W25Q32 (SPI) */
#define BOARD_FLASH_CS_PORT    FLASH_CS_GPIO_Port   /* PB12, idle High */
#define BOARD_FLASH_CS_PIN     FLASH_CS_Pin

/* ----------------------------------------------------------------- OV7670 */
#define BOARD_CAM_RESET_PORT   CAM_RESET_GPIO_Port  /* PC11, 0 = reset      */
#define BOARD_CAM_RESET_PIN    CAM_RESET_Pin
/* LR5: green LED LD2 of the Nucleo, blinked by the Heartbeat AO. */
#define BOARD_STATUS_LED_PORT  GPIOA                /* PA5, 1 = on          */
#define BOARD_STATUS_LED_PIN   GPIO_PIN_5

#define BOARD_CAM_PWDN_PORT    CAM_PWDN_GPIO_Port   /* PC12, 1 = power down */
#define BOARD_CAM_PWDN_PIN     CAM_PWDN_Pin
#define BOARD_CAM_VSYNC_PORT   CAM_VSYNC_GPIO_Port  /* PC8                  */
#define BOARD_CAM_VSYNC_PIN    CAM_VSYNC_Pin
#define BOARD_CAM_HREF_PORT    CAM_HREF_GPIO_Port   /* PC10                 */
#define BOARD_CAM_HREF_PIN     CAM_HREF_Pin
#define BOARD_CAM_PCLK_PORT    CAM_PCLK_GPIO_Port   /* PA10                 */
#define BOARD_CAM_PCLK_PIN     CAM_PCLK_Pin
#define BOARD_CAM_DATA_PORT    GPIOC                /* D0..D7 = PC0..PC7    */
#define BOARD_CAM_DATA_MASK    0x00FFu              /* byte = IDR & mask    */
/* XCLK: MCO1 on PA8 (HSI 16 MHz), configured by CubeMX in SystemClock_Config(). */

/* ---------------------------------------------------- debug marker (LA) */
/* PB0 = Arduino A3 (CN8-4) / CN7-34. GPIO_Output, start Low, CubeMX label DBG_MARKER.
 * Toggled around events to measure latency with the logic analyzer (e.g. event -> VSYNC). */
#define BOARD_DBG_MARKER_PORT  DBG_MARKER_GPIO_Port
#define BOARD_DBG_MARKER_PIN   DBG_MARKER_Pin

/* ------------------------------------- task priority on pins (LR5) */
/* PB1, PB2, PB4, PB5: the priority of the running task, bit 0 on PB1 to bit 3
 * on PB5 (Platform/prio_pins.h). Set up in board.c, not in firmware.ioc.
 * GPIOB is clocked by MX_GPIO_Init(). */
#define BOARD_PRIO_PINS_PORT   GPIOB

/* ------------------------------------------------- user button B1 (LR3) */
/* B1 USER on PC13: pull-up on the NUCLEO board, low while pressed (UM1724).
 * Set up in board.c, not in firmware.ioc, like the console interrupt. Both
 * edges: the debounce in App/button.c needs the release as well. */
#define BOARD_BUTTON_PORT          GPIOC
#define BOARD_BUTTON_PIN           GPIO_PIN_13
#define BOARD_BUTTON_IRQn          EXTI15_10_IRQn
#define BOARD_BUTTON_IRQHandler    EXTI15_10_IRQHandler
#define BOARD_BUTTON_IRQ_PRIORITY  6u /* below the console receive (5) */

/* ------------------------------------------ OV7670 frame start (LR5) */
/* VSYNC on PC8: EXTI line 8, both edges, so the interrupt can tell a real VSYNC
 * pulse (>= 300 us) from a glitch. Enabled only while the Camera waits for a
 * frame. Set up in cam_capture.c, not in firmware.ioc. */
#define BOARD_CAM_VSYNC_IRQn        EXTI9_5_IRQn
#define BOARD_CAM_VSYNC_IRQHandler  EXTI9_5_IRQHandler
#define BOARD_CAM_VSYNC_IRQ_PRIORITY 6u /* like the button */

/* Pattern written over the free RAM below the stack at boot (MEM command). */
#define BOARD_STACK_PAINT          0xC5C5C5C5u
#define BOARD_STACK_PAINT_GUARD    64u /* bytes left unpainted below the SP */

/* I2C addresses are board knowledge too, but HAL-free: see BOARD_ADDR_* in board.h. */

#endif /* PLATFORM_BOARD_CONFIG_H */
