#include "tim.h"

TIM_HandleTypeDef htim2;

void MX_TIM2_Init(void) {
    htim2.Instance = TIM2;
    /* APB1 timers run at 2 * PCLK1 = 90 MHz when APB1 prescaler is 4. */
    htim2.Init.Prescaler = 89U;
    htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim2.Init.Period = 0xFFFFFFFFU;
    htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&htim2) != HAL_OK) {
        Error_Handler();
    }
    TIM_ClockConfigTypeDef clock_source = {0};
    clock_source.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
    if (HAL_TIM_ConfigClockSource(&htim2, &clock_source) != HAL_OK) {
        Error_Handler();
    }
    if (HAL_TIM_Base_Start(&htim2) != HAL_OK) {
        Error_Handler();
    }
}
