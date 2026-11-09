#include "onewire_stm32.h"

#include "main.h"
#include "microsecond_time.h"

#include "stm32f4xx_hal.h"

enum {
    TL_ONEWIRE_RESET_LOW_US = 480U,
    TL_ONEWIRE_PRESENCE_SAMPLE_US = 70U,
    TL_ONEWIRE_RESET_RECOVERY_US = 410U,
    TL_ONEWIRE_WRITE_1_LOW_US = 6U,
    TL_ONEWIRE_WRITE_1_SLOT_US = 70U,
    TL_ONEWIRE_WRITE_0_LOW_US = 60U,
    TL_ONEWIRE_WRITE_0_SLOT_US = 70U,
    TL_ONEWIRE_READ_LOW_US = 6U,
    TL_ONEWIRE_READ_SAMPLE_US = 9U,
    TL_ONEWIRE_READ_SLOT_US = 70U
};

static void tl_onewire_delay_us(uint32_t delay_us) {
    uint32_t start = tl_microseconds_now();
    while (tl_microseconds_elapsed(start, tl_microseconds_now()) < delay_us) {
    }
}

static uint32_t tl_onewire_enter_critical(void) {
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    return primask;
}

static void tl_onewire_leave_critical(uint32_t primask) {
    if ((primask & 1U) == 0U) {
        __enable_irq();
    }
}

static void tl_onewire_drive_low(void) {
    ONEWIRE_BUS_GPIO_Port->BSRR = (uint32_t)ONEWIRE_BUS_Pin << 16U;
}

static void tl_onewire_release(void) {
    ONEWIRE_BUS_GPIO_Port->BSRR = ONEWIRE_BUS_Pin;
}

static bool tl_onewire_read_line(void) {
    return (ONEWIRE_BUS_GPIO_Port->IDR & ONEWIRE_BUS_Pin) != 0U;
}

static bool tl_onewire_stm32_reset(void *context) {
    uint32_t primask;
    bool present;

    (void)context;
    primask = tl_onewire_enter_critical();
    tl_onewire_drive_low();
    tl_onewire_delay_us(TL_ONEWIRE_RESET_LOW_US);
    tl_onewire_release();
    tl_onewire_delay_us(TL_ONEWIRE_PRESENCE_SAMPLE_US);
    present = !tl_onewire_read_line();
    tl_onewire_delay_us(TL_ONEWIRE_RESET_RECOVERY_US);
    tl_onewire_leave_critical(primask);
    return present;
}

static void tl_onewire_stm32_write_bit(void *context, bool bit) {
    uint32_t primask;

    (void)context;
    primask = tl_onewire_enter_critical();
    tl_onewire_drive_low();
    if (bit) {
        tl_onewire_delay_us(TL_ONEWIRE_WRITE_1_LOW_US);
        tl_onewire_release();
        tl_onewire_delay_us(TL_ONEWIRE_WRITE_1_SLOT_US - TL_ONEWIRE_WRITE_1_LOW_US);
    } else {
        tl_onewire_delay_us(TL_ONEWIRE_WRITE_0_LOW_US);
        tl_onewire_release();
        tl_onewire_delay_us(TL_ONEWIRE_WRITE_0_SLOT_US - TL_ONEWIRE_WRITE_0_LOW_US);
    }
    tl_onewire_leave_critical(primask);
}

static bool tl_onewire_stm32_read_bit(void *context) {
    uint32_t primask;
    bool bit;

    (void)context;
    primask = tl_onewire_enter_critical();
    tl_onewire_drive_low();
    tl_onewire_delay_us(TL_ONEWIRE_READ_LOW_US);
    tl_onewire_release();
    tl_onewire_delay_us(TL_ONEWIRE_READ_SAMPLE_US);
    bit = tl_onewire_read_line();
    tl_onewire_delay_us(TL_ONEWIRE_READ_SLOT_US - TL_ONEWIRE_READ_LOW_US -
                        TL_ONEWIRE_READ_SAMPLE_US);
    tl_onewire_leave_critical(primask);
    return bit;
}

TlOneWireBus tl_onewire_stm32_bus(void) {
    TlOneWireBus bus = {
        .context = NULL,
        .reset = tl_onewire_stm32_reset,
        .write_bit = tl_onewire_stm32_write_bit,
        .read_bit = tl_onewire_stm32_read_bit,
    };
    tl_onewire_release();
    return bus;
}
