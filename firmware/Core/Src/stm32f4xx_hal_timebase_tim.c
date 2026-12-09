/*
 * HAL time base on TIM11 instead of SysTick (LR4): FreeRTOS takes SysTick for
 * its own tick, HAL_GetTick() and HAL_Delay() keep a 1 ms tick from TIM11.
 * Same shape as CubeMX "Timebase Source = TIM11"
 * (Drivers/.../stm32f4xx_hal_timebase_tim_template.c, there with TIM6).
 *
 * TIM11 sits on APB2 (84 MHz, prescaler 1, RM0383 section 6.2), counts at
 * 1 MHz and overflows every 1000 counts.
 */
#include "stm32f4xx_hal.h"

TIM_HandleTypeDef htim11;

HAL_StatusTypeDef HAL_InitTick(uint32_t TickPriority)
{
    RCC_ClkInitTypeDef clk;
    uint32_t latency;
    HAL_RCC_GetClockConfig(&clk, &latency);
    /* A timer on a divided APB runs at twice the bus clock. */
    uint32_t tim_clock = HAL_RCC_GetPCLK2Freq();
    if (clk.APB2CLKDivider != RCC_HCLK_DIV1) {
        tim_clock *= 2U;
    }

    __HAL_RCC_TIM11_CLK_ENABLE();
    htim11.Instance = TIM11;
    htim11.Init.Prescaler = tim_clock / 1000000U - 1U;
    htim11.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim11.Init.Period = 1000U - 1U;
    htim11.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim11.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    /* Called again from HAL_RCC_ClockConfig() once the PLL runs: start over. */
    (void)HAL_TIM_Base_Stop_IT(&htim11);
    htim11.State = HAL_TIM_STATE_RESET;
    if (HAL_TIM_Base_Init(&htim11) != HAL_OK) {
        return HAL_ERROR;
    }
    if (TickPriority >= (1UL << __NVIC_PRIO_BITS)) {
        return HAL_ERROR;
    }
    HAL_NVIC_SetPriority(TIM1_TRG_COM_TIM11_IRQn, TickPriority, 0U);
    uwTickPrio = TickPriority;
    HAL_NVIC_EnableIRQ(TIM1_TRG_COM_TIM11_IRQn);
    return HAL_TIM_Base_Start_IT(&htim11);
}

void HAL_SuspendTick(void)
{
    __HAL_TIM_DISABLE_IT(&htim11, TIM_IT_UPDATE);
}

void HAL_ResumeTick(void)
{
    __HAL_TIM_ENABLE_IT(&htim11, TIM_IT_UPDATE);
}

/* The only timer interrupt in the firmware: every update is a HAL tick. */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM11) {
        HAL_IncTick();
    }
}

void TIM1_TRG_COM_TIM11_IRQHandler(void)
{
    HAL_TIM_IRQHandler(&htim11);
}
