#ifndef LED_MATRIX_H
#define LED_MATRIX_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize the onboard 19-LED SK6805 matrix (PF2 enable, PA7 data).
 */
void led_matrix_init(void);

/**
 * @brief Set all 19 LEDs to one RGB color (0-255 per channel).
 */
void led_matrix_show(uint8_t red, uint8_t green, uint8_t blue);

/**
 * @brief Turn the matrix off.
 */
void led_matrix_off(void);

/**
 * @brief True when the matrix driver has been initialized.
 */
bool led_matrix_ready(void);

#ifdef __cplusplus
}
#endif

#endif /* LED_MATRIX_H */
