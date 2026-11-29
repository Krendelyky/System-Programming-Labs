/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32f4xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define CAM_D0_Pin GPIO_PIN_0
#define CAM_D0_GPIO_Port GPIOC
#define CAM_D1_Pin GPIO_PIN_1
#define CAM_D1_GPIO_Port GPIOC
#define CAM_D2_Pin GPIO_PIN_2
#define CAM_D2_GPIO_Port GPIOC
#define CAM_D3_Pin GPIO_PIN_3
#define CAM_D3_GPIO_Port GPIOC
#define CAM_D4_Pin GPIO_PIN_4
#define CAM_D4_GPIO_Port GPIOC
#define CAM_D5_Pin GPIO_PIN_5
#define CAM_D5_GPIO_Port GPIOC
#define DBG_MARKER_Pin GPIO_PIN_0
#define DBG_MARKER_GPIO_Port GPIOB
#define FLASH_CS_Pin GPIO_PIN_12
#define FLASH_CS_GPIO_Port GPIOB
#define CAM_D6_Pin GPIO_PIN_6
#define CAM_D6_GPIO_Port GPIOC
#define CAM_D7_Pin GPIO_PIN_7
#define CAM_D7_GPIO_Port GPIOC
#define CAM_VSYNC_Pin GPIO_PIN_8
#define CAM_VSYNC_GPIO_Port GPIOC
#define CAM_PCLK_Pin GPIO_PIN_10
#define CAM_PCLK_GPIO_Port GPIOA
#define CAM_HREF_Pin GPIO_PIN_10
#define CAM_HREF_GPIO_Port GPIOC
#define CAM_RESET_Pin GPIO_PIN_11
#define CAM_RESET_GPIO_Port GPIOC
#define CAM_PWDN_Pin GPIO_PIN_12
#define CAM_PWDN_GPIO_Port GPIOC

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
