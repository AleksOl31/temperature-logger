# Аппаратная конфигурация

Целевая плата — Nucleo-F446RE (STM32F446RE, Cortex-M4F).

| Функция | Вывод | Конфигурация |
|---|---|---|
| Nextion TX/RX | PA9 / PA10 | USART1, 115200 8N1 |
| 1-Wire | PB5 | GPIO open-drain, внешняя подтяжка требуется аппаратно |
| MAX3485 TX/RX | PC6 / PC7 | USART6 |
| MAX3485 DE/RE | PB4 | GPIO output, reset = low (передатчик выключен) |
| SWD | PA13 / PA14 | SWDIO / SWCLK |

Целевая частота — 180 МГц от HSE bypass 8 МГц (ST-LINK MCO), PLL M=4, N=180,
P=2. APB1 = 45 МГц, APB2 = 90 МГц. TIM2 резервируется для будущей 1-Wire
временной базы; его окончательную генерацию необходимо перепроверить в CubeMX GUI.
