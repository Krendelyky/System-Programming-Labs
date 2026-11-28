/*
 * Board knowledge: pins and peripheral handles of the NUCLEO-F411RE setup.
 * This is the only place outside Core/ that names them. Keep it in sync with
 * the pinout table and firmware.ioc.
 */
#ifndef BOARD_H
#define BOARD_H

#include "stm32f4xx_hal.h"

/* Handles are defined and initialised by the CubeMX code in Core/. */
extern I2C_HandleTypeDef hi2c1;   /* PB8 SCL, PB9 SDA */
extern SPI_HandleTypeDef hspi1;   /* PA5 SCK, PA6 MISO, PA7 MOSI */
extern UART_HandleTypeDef huart2; /* PA2 TX, PA3 RX (ST-LINK VCP) */

#define BOARD_I2C            (&hi2c1)
#define BOARD_FLASH_SPI      (&hspi1)
#define BOARD_CONSOLE_UART   (&huart2)

#define BOARD_FLASH_CS_PORT  GPIOB
#define BOARD_FLASH_CS_PIN   GPIO_PIN_6

#define BOARD_BUS_TIMEOUT_MS 50U

#endif /* BOARD_H */
