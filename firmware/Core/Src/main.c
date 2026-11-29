/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

SPI_HandleTypeDef hspi2;

UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_SPI2_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
int _write(int fd, char *p, int n) {
    (void)fd;
    HAL_UART_Transmit(&huart2, (uint8_t*)p, (uint16_t)n, HAL_MAX_DELAY);
    return n;
}

void Hardware_BringUp_Check(void) {
    printf("[INIT] Scanning I2C1 bus (PB8=SCL, PB9=SDA)...\r\n");
    uint8_t found = 0;
    for (uint8_t addr = 1; addr < 128; addr++) {
        if (HAL_I2C_IsDeviceReady(&hi2c1, (uint16_t)(addr << 1), 2, 10) == HAL_OK) {
            printf("  -> [HAL_OK] Found I2C device at 0x%02X\r\n", addr);
            found++;
        }
    }
    if (found == 0) {
        printf("  -> [WARN] No I2C ACK received (check wiring)\r\n");
    }
}

static HAL_StatusTypeDef i2c_rd(uint8_t addr, uint8_t reg, uint8_t *v) {
    return HAL_I2C_Mem_Read(&hi2c1, (uint16_t)(addr << 1), reg, I2C_MEMADD_SIZE_8BIT, v, 1, 20);
}

/* SCCB has no repeated START: register address write and data read are separate transfers */
static HAL_StatusTypeDef sccb_rd(uint8_t reg, uint8_t *v) {
    if (HAL_I2C_Master_Transmit(&hi2c1, 0x21 << 1, &reg, 1, 20) != HAL_OK) return HAL_ERROR;
    return HAL_I2C_Master_Receive(&hi2c1, 0x21 << 1, v, 1, 20);
}

/* Machine-readable line: SELFTEST,<device>,<OK|FAIL>,<key=value>... */
static void report_id(const char *dev, HAL_StatusTypeDef st, uint8_t got, uint8_t exp) {
    printf("SELFTEST,%s,%s,id=0x%02X,exp=0x%02X\r\n", dev,
           (st == HAL_OK && got == exp) ? "OK" : "FAIL", got, exp);
}

static void Camera_HardReset(void) {
    HAL_GPIO_WritePin(CAM_PWDN_GPIO_Port, CAM_PWDN_Pin, GPIO_PIN_RESET);   /* power on */
    HAL_GPIO_WritePin(CAM_RESET_GPIO_Port, CAM_RESET_Pin, GPIO_PIN_RESET); /* reset active */
    HAL_Delay(5);
    HAL_GPIO_WritePin(CAM_RESET_GPIO_Port, CAM_RESET_Pin, GPIO_PIN_SET);
    HAL_Delay(10);
}

void SelfTest(void) {
    uint8_t v;
    v = 0; report_id("lsm303d",    i2c_rd(0x1D, 0x0F, &v), v, 0x49);  /* WHO_AM_I */
    v = 0; report_id("l3gd20",     i2c_rd(0x6B, 0x0F, &v), v, 0xD4);  /* WHO_AM_I */
    v = 0; report_id("bmp180",     i2c_rd(0x77, 0xD0, &v), v, 0x55);  /* chip id */
    v = 0; report_id("ov7670_pid", sccb_rd(0x0A, &v), v, 0x76);
    v = 0; report_id("ov7670_ver", sccb_rd(0x0B, &v), v, 0x73);

    uint8_t cmd = 0x9F, id[3] = {0};
    HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_RESET);
    HAL_StatusTypeDef st = HAL_SPI_Transmit(&hspi2, &cmd, 1, 20);
    if (st == HAL_OK) st = HAL_SPI_Receive(&hspi2, id, 3, 20);
    HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_SET);
    printf("SELFTEST,w25q32,%s,jedec=%02X%02X%02X,exp=EF4016\r\n",
           (st == HAL_OK && id[0] == 0xEF && id[1] == 0x40 && id[2] == 0x16) ? "OK" : "FAIL",
           id[0], id[1], id[2]);
}
/* ---------------------------------------------------------------------------
 * UART console for reproducible logic-analyzer captures (LR2, stage 6).
 * Each command starts exactly one kind of bus transaction; DBG_MARKER (PB0)
 * is High while a command runs. Lines starting with CAP, are machine-readable.
 * Temporary bring-up code: moves to App/cli.c with the layered architecture.
 * ------------------------------------------------------------------------- */
#define FLASH_TEST_ADDR 0x3FF000u   /* last 4 KB sector of W25Q32 */

static void marker(int on)
{
    HAL_GPIO_WritePin(DBG_MARKER_GPIO_Port, DBG_MARKER_Pin, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* One SPI transaction with CS held low: tx bytes, then optional rx bytes. */
static HAL_StatusTypeDef flash_xfer(uint8_t *tx, uint16_t ntx, uint8_t *rx, uint16_t nrx)
{
    HAL_StatusTypeDef st;
    HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_RESET);
    st = HAL_SPI_Transmit(&hspi2, tx, ntx, 50);
    if (st == HAL_OK && nrx > 0) st = HAL_SPI_Receive(&hspi2, rx, nrx, 50);
    HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_SET);
    return st;
}

static HAL_StatusTypeDef flash_wait_ready(uint32_t timeout_ms)
{
    uint8_t cmd = 0x05, sr = 0x01;          /* Read Status Register-1, bit0 = BUSY */
    uint32_t t0 = HAL_GetTick();
    while (sr & 0x01u) {
        if (flash_xfer(&cmd, 1, &sr, 1) != HAL_OK) return HAL_ERROR;
        if (HAL_GetTick() - t0 > timeout_ms) return HAL_TIMEOUT;
    }
    return HAL_OK;
}

static void put_addr(uint8_t *p, uint32_t a)
{
    p[0] = (uint8_t)(a >> 16); p[1] = (uint8_t)(a >> 8); p[2] = (uint8_t)a;
}

static void cmd_i2c(void)
{
    uint8_t v, cal[22] = {0};
    v = 0; report_id("lsm303d", i2c_rd(0x1D, 0x0F, &v), v, 0x49);
    v = 0; report_id("l3gd20",  i2c_rd(0x6B, 0x0F, &v), v, 0xD4);
    v = 0; report_id("bmp180",  i2c_rd(0x77, 0xD0, &v), v, 0x55);
    /* multi-byte read: BMP180 calibration coefficients 0xAA..0xBF */
    HAL_StatusTypeDef st = HAL_I2C_Mem_Read(&hi2c1, 0x77 << 1, 0xAA, I2C_MEMADD_SIZE_8BIT,
                                            cal, sizeof cal, 50);
    printf("CAP,bmp180_calib,%s,data=", st == HAL_OK ? "OK" : "FAIL");
    for (unsigned i = 0; i < sizeof cal; i++) printf("%02X", cal[i]);
    printf("\r\n");
}

static void cmd_sccb(void)
{
    uint8_t v;
    v = 0; report_id("ov7670_pid", sccb_rd(0x0A, &v), v, 0x76);
    v = 0; report_id("ov7670_ver", sccb_rd(0x0B, &v), v, 0x73);
}

static void cmd_spi_id(void)
{
    uint8_t cmd = 0x9F, id[3] = {0};
    HAL_StatusTypeDef st = flash_xfer(&cmd, 1, id, 3);
    printf("CAP,w25q32_jedec,%s,jedec=%02X%02X%02X\r\n",
           (st == HAL_OK && id[0] == 0xEF && id[1] == 0x40 && id[2] == 0x16) ? "OK" : "FAIL",
           id[0], id[1], id[2]);
}

/* WREN -> sector erase -> WREN -> page program 16 bytes -> read back and compare */
static void cmd_spi_write(void)
{
    uint8_t wren = 0x06, erase[4] = {0x20}, prog[4 + 16] = {0x02}, rd[4] = {0x03}, back[16] = {0};
    HAL_StatusTypeDef st;
    put_addr(&erase[1], FLASH_TEST_ADDR);
    put_addr(&prog[1], FLASH_TEST_ADDR);
    put_addr(&rd[1], FLASH_TEST_ADDR);
    for (unsigned i = 0; i < 16; i++) prog[4 + i] = (uint8_t)(0xA0 + i);

    st = flash_xfer(&wren, 1, NULL, 0);
    if (st == HAL_OK) st = flash_xfer(erase, sizeof erase, NULL, 0);
    if (st == HAL_OK) st = flash_wait_ready(500);
    if (st == HAL_OK) st = flash_xfer(&wren, 1, NULL, 0);
    if (st == HAL_OK) st = flash_xfer(prog, sizeof prog, NULL, 0);
    if (st == HAL_OK) st = flash_wait_ready(10);
    if (st == HAL_OK) st = flash_xfer(rd, sizeof rd, back, sizeof back);

    int same = (st == HAL_OK) && memcmp(back, &prog[4], sizeof back) == 0;
    printf("CAP,w25q32_write,%s,addr=0x%06lX,read=", same ? "OK" : "FAIL", (unsigned long)FLASH_TEST_ADDR);
    for (unsigned i = 0; i < sizeof back; i++) printf("%02X", back[i]);
    printf("\r\n");
}

/* Deliberate anomaly: address with no device on the bus -> NACK */
static void cmd_bad_addr(void)
{
    uint8_t dummy = 0x00;
    HAL_StatusTypeDef st = HAL_I2C_Master_Transmit(&hi2c1, 0x50 << 1, &dummy, 1, 20);
    printf("CAP,i2c_bad_addr,%s,addr=0x50,hal=%d,i2c_err=0x%02lX\r\n",
           st == HAL_OK ? "UNEXPECTED_ACK" : "NACK", (int)st, (unsigned long)HAL_I2C_GetError(&hi2c1));
}

static void spi_set_prescaler(uint32_t br, const char *name)
{
    hspi2.Init.BaudRatePrescaler = br;
    HAL_StatusTypeDef st = HAL_SPI_Init(&hspi2);
    printf("CAP,spi2_speed,%s,prescaler=%s\r\n", st == HAL_OK ? "OK" : "FAIL", name);
}

/* OV7670 CLKRC (0x11): internal clock = XCLK / (n + 1); slows PCLK for capture */
static void cmd_cam_clk(unsigned long n)
{
    uint8_t w[2] = {0x11, (uint8_t)(n & 0x3Fu)}, v = 0;
    HAL_StatusTypeDef st = HAL_I2C_Master_Transmit(&hi2c1, 0x21 << 1, w, 2, 20);
    if (st == HAL_OK) st = sccb_rd(0x11, &v);
    printf("CAP,ov7670_clkrc,%s,clkrc=0x%02X\r\n", (st == HAL_OK && v == w[1]) ? "OK" : "FAIL", v);
}

static void cli_help(void)
{
    printf("commands: help, selftest, i2c, sccb, spi_id, spi_write, bad_addr,\r\n"
           "          spi_slow (/32), spi_fast (/4), cam_clk <0..63>, uart\r\n");
}

static void cli_exec(char *s)
{
    marker(1);
    if (strcmp(s, "help") == 0)            cli_help();
    else if (strcmp(s, "selftest") == 0)   SelfTest();
    else if (strcmp(s, "i2c") == 0)        cmd_i2c();
    else if (strcmp(s, "sccb") == 0)       cmd_sccb();
    else if (strcmp(s, "spi_id") == 0)     cmd_spi_id();
    else if (strcmp(s, "spi_write") == 0)  cmd_spi_write();
    else if (strcmp(s, "bad_addr") == 0)   cmd_bad_addr();
    else if (strcmp(s, "spi_slow") == 0)   spi_set_prescaler(SPI_BAUDRATEPRESCALER_32, "32");
    else if (strcmp(s, "spi_fast") == 0)   spi_set_prescaler(SPI_BAUDRATEPRESCALER_4, "4");
    else if (strncmp(s, "cam_clk ", 8) == 0) cmd_cam_clk(strtoul(s + 8, NULL, 0));
    else if (strcmp(s, "uart") == 0)       printf("CAP,uart,OK,text=UART 0123456789 ABCDEF\r\n");
    else if (s[0] != '\0')                 printf("unknown command: %s (try help)\r\n", s);
    marker(0);
}

void Cli_Poll(void)
{
    static char buf[32];
    static unsigned len;
    uint8_t c;
    if (HAL_UART_Receive(&huart2, &c, 1, 10) != HAL_OK) return;
    if (c == '\r' || c == '\n') {
        if (len == 0 && c == '\n') return;          /* second half of CR LF */
        buf[len] = '\0';
        printf("%s\r\n", buf);   /* echo the whole line: per-char echo loses RX bytes */
        cli_exec(buf);
        len = 0;
        printf("> ");
    } else if ((c == 8 || c == 127) && len > 0) {
        len--;
    } else if (c >= 32 && c < 127 && len < sizeof buf - 1) {
        buf[len++] = (char)c;
    }
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_I2C1_Init();
  MX_USART2_UART_Init();
  MX_SPI2_Init();
  /* USER CODE BEGIN 2 */
  setvbuf(stdout, NULL, _IONBF, 0);
  printf("\r\n========================================\r\n");
  printf("hello from STM32 Nucleo-F411RE!\r\n");
  Camera_HardReset();
  Hardware_BringUp_Check();
  SelfTest();
  printf("\r\nconsole ready, type help\r\n> ");
  printf("========================================\r\n");
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    Cli_Poll();
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 8;
  RCC_OscInitStruct.PLL.PLLN = 84;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
  HAL_RCC_MCOConfig(RCC_MCO1, RCC_MCO1SOURCE_HSI, RCC_MCODIV_1);
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.ClockSpeed = 100000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief SPI2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI2_Init(void)
{

  /* USER CODE BEGIN SPI2_Init 0 */

  /* USER CODE END SPI2_Init 0 */

  /* USER CODE BEGIN SPI2_Init 1 */

  /* USER CODE END SPI2_Init 1 */
  /* SPI2 parameter configuration*/
  hspi2.Instance = SPI2;
  hspi2.Init.Mode = SPI_MODE_MASTER;
  hspi2.Init.Direction = SPI_DIRECTION_2LINES;
  hspi2.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi2.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi2.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi2.Init.NSS = SPI_NSS_SOFT;
  hspi2.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;
  hspi2.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi2.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi2.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi2.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI2_Init 2 */

  /* USER CODE END SPI2_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(DBG_MARKER_GPIO_Port, DBG_MARKER_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(FLASH_CS_GPIO_Port, FLASH_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(CAM_RESET_GPIO_Port, CAM_RESET_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(CAM_PWDN_GPIO_Port, CAM_PWDN_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pins : CAM_D0_Pin CAM_D1_Pin CAM_D2_Pin CAM_D3_Pin
                           CAM_D4_Pin CAM_D5_Pin CAM_D6_Pin CAM_D7_Pin
                           CAM_VSYNC_Pin CAM_HREF_Pin */
  GPIO_InitStruct.Pin = CAM_D0_Pin|CAM_D1_Pin|CAM_D2_Pin|CAM_D3_Pin
                          |CAM_D4_Pin|CAM_D5_Pin|CAM_D6_Pin|CAM_D7_Pin
                          |CAM_VSYNC_Pin|CAM_HREF_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pin : DBG_MARKER_Pin */
  GPIO_InitStruct.Pin = DBG_MARKER_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(DBG_MARKER_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : FLASH_CS_Pin */
  GPIO_InitStruct.Pin = FLASH_CS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(FLASH_CS_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : PA8 */
  GPIO_InitStruct.Pin = GPIO_PIN_8;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF0_MCO;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : CAM_PCLK_Pin */
  GPIO_InitStruct.Pin = CAM_PCLK_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(CAM_PCLK_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : CAM_RESET_Pin CAM_PWDN_Pin */
  GPIO_InitStruct.Pin = CAM_RESET_Pin|CAM_PWDN_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
