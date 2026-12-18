#ifndef HARDWARE_CONFIG_H
#define HARDWARE_CONFIG_H

#ifndef NATIVE_TEST
#include "stm32f4xx_hal.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Buttons on the P2 20x2 header (active LOW with internal pull-up).
 * P2 pins: PG0=16, PG1=19, PG2=22, PG3=21. Button to GND. */
#define BTN1_PIN                    GPIO_PIN_0
#define BTN1_PORT                   GPIOG

#define BTN2_PIN                    GPIO_PIN_1
#define BTN2_PORT                   GPIOG

#define BTN3_PIN                    GPIO_PIN_2
#define BTN3_PORT                   GPIOG

#define BTN4_PIN                    GPIO_PIN_3
#define BTN4_PORT                   GPIOG

/* External user button (PA0, P2 pin 12, active LOW to GND with pull-up) */
#define USER_BTN_PIN                GPIO_PIN_0
#define USER_BTN_PORT               GPIOA

/* Bench mode: on-board keys substitute B1-B3 and USER.
 * LEFT=PC0 (B1), DOWN=PC1 (B2), UP=PC5 (B3), RIGHT=PC4 (USER play/pause).
 * All active LOW with internal pull-up. External B4 stays on PG3. */
#define ONBOARD_BTN1_PIN            GPIO_PIN_0
#define ONBOARD_BTN1_PORT           GPIOC
#define ONBOARD_BTN2_PIN            GPIO_PIN_1
#define ONBOARD_BTN2_PORT           GPIOC
#define ONBOARD_BTN3_PIN            GPIO_PIN_5
#define ONBOARD_BTN3_PORT           GPIOC
#define ONBOARD_USER_PIN            GPIO_PIN_4
#define ONBOARD_USER_PORT           GPIOC

/* External RGB LEDs on the P2 header (active HIGH).
 * P2 pins: PG5=23 (red), PG6=26 (green), PG7=28 (blue).
 * LED anode -> 330 ohm -> pin; cathode -> GND. */
#define LED_RED_PIN                 GPIO_PIN_5
#define LED_RED_PORT                GPIOG

#define LED_GREEN_PIN               GPIO_PIN_6
#define LED_GREEN_PORT              GPIOG

#define LED_BLUE_PIN                GPIO_PIN_7
#define LED_BLUE_PORT               GPIOG

/* Audio speaker on P2 pin 5: PB6 / TIM4_CH1 (AF2).
 * PB6 -> 100 ohm -> speaker -> GND. */
#define AUDIO_PIN                   GPIO_PIN_6
#define AUDIO_PORT                  GPIOB

/* Onboard active buzzer (fallback audible output when no external speaker
 * is wired). Active-high on PB0. */
#define BUZZER_PIN                  GPIO_PIN_0
#define BUZZER_PORT                 GPIOB

/* Potentiometer ADC Pin (PA1 / ADC1 Channel 1) */
#define POT_ADC_PIN                 GPIO_PIN_1
#define POT_ADC_PORT                GPIOA
#define POT_ADC_CHANNEL             ADC_CHANNEL_1

/* ST7789 FSMC 8080 LCD Non-FSMC and Control Pins */
#define LCD_RST_PIN                 GPIO_PIN_3
#define LCD_RST_PORT                GPIOD

#define LCD_BL_PIN                  GPIO_PIN_9
#define LCD_BL_PORT                 GPIOF

#define LCD_CS_PIN                  GPIO_PIN_10
#define LCD_CS_PORT                 GPIOG

#define LCD_RS_PIN                  GPIO_PIN_13
#define LCD_RS_PORT                 GPIOD

#define LCD_WR_PIN                  GPIO_PIN_5
#define LCD_WR_PORT                 GPIOD

#define LCD_RD_PIN                  GPIO_PIN_4
#define LCD_RD_PORT                 GPIOD

/* UART Configuration */
#define UART_BAUDRATE               115200

#ifdef __cplusplus
}
#endif

#endif /* HARDWARE_CONFIG_H */
