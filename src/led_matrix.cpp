#include "led_matrix.h"

#ifndef NATIVE_TEST
#include "stm32f4xx_hal.h"

#define LED_MATRIX_LEDS         19U
#define LED_MATRIX_DATA_PORT    GPIOA
#define LED_MATRIX_DATA_PIN     GPIO_PIN_7
#define LED_MATRIX_ENABLE_PORT  GPIOF
#define LED_MATRIX_ENABLE_PIN   GPIO_PIN_2

/* Verified Spark-1 SK6805 path (PF2 active-low enable, PA7 data chain).
 * 840 kHz bit timing: T0H=40/T0L=160, T1H=140/T1L=60 CPU cycles at 168 MHz. */

static bool s_initialized = false;

static void delay_cycles(uint32_t cycles) {
    const uint32_t start = DWT->CYCCNT;
    while ((DWT->CYCCNT - start) < cycles) {
    }
}

static void send_byte(uint8_t value) {
    for (uint8_t mask = 0x80U; mask != 0U; mask >>= 1U) {
        if ((value & mask) != 0U) {
            LED_MATRIX_DATA_PORT->BSRR = LED_MATRIX_DATA_PIN;
            delay_cycles(140U);
            LED_MATRIX_DATA_PORT->BSRR = (uint32_t)LED_MATRIX_DATA_PIN << 16U;
            delay_cycles(60U);
        } else {
            LED_MATRIX_DATA_PORT->BSRR = LED_MATRIX_DATA_PIN;
            delay_cycles(40U);
            LED_MATRIX_DATA_PORT->BSRR = (uint32_t)LED_MATRIX_DATA_PIN << 16U;
            delay_cycles(160U);
        }
    }
}

void led_matrix_init(void) {
    if (s_initialized) return;

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Pin = LED_MATRIX_DATA_PIN;
    HAL_GPIO_Init(LED_MATRIX_DATA_PORT, &gpio);
    HAL_GPIO_WritePin(LED_MATRIX_DATA_PORT, LED_MATRIX_DATA_PIN, GPIO_PIN_RESET);

    gpio.Pin = LED_MATRIX_ENABLE_PIN;
    HAL_GPIO_Init(LED_MATRIX_ENABLE_PORT, &gpio);
    HAL_GPIO_WritePin(LED_MATRIX_ENABLE_PORT, LED_MATRIX_ENABLE_PIN, GPIO_PIN_SET);

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    s_initialized = true;
}

void led_matrix_show(uint8_t red, uint8_t green, uint8_t blue) {
    if (!s_initialized || (red == 0U && green == 0U && blue == 0U)) {
        led_matrix_off();
        return;
    }

    __disable_irq();
    HAL_GPIO_WritePin(LED_MATRIX_ENABLE_PORT, LED_MATRIX_ENABLE_PIN, GPIO_PIN_RESET);
    delay_cycles(1700U);

    for (uint32_t led = 0U; led < LED_MATRIX_LEDS; ++led) {
        send_byte(green);
        send_byte(red);
        send_byte(blue);
    }

    LED_MATRIX_DATA_PORT->BSRR = (uint32_t)LED_MATRIX_DATA_PIN << 16U;
    delay_cycles(17000U);
    __enable_irq();
}

void led_matrix_off(void) {
    if (!s_initialized) return;
    LED_MATRIX_DATA_PORT->BSRR = (uint32_t)LED_MATRIX_DATA_PIN << 16U;
    HAL_GPIO_WritePin(LED_MATRIX_ENABLE_PORT, LED_MATRIX_ENABLE_PIN, GPIO_PIN_SET);
}

bool led_matrix_ready(void) {
    return s_initialized;
}

#else

/* Native test stubs */
void led_matrix_init(void) {}
void led_matrix_show(uint8_t red, uint8_t green, uint8_t blue) { (void)red; (void)green; (void)blue; }
void led_matrix_off(void) {}
bool led_matrix_ready(void) { return false; }

#endif
