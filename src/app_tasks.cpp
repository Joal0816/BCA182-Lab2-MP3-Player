#include "app_tasks.h"
#include "player_state.h"
#include "button_decoder.h"
#include "volume_control.h"
#include "audio_engine.h"
#include "lcd_driver.h"
#include "song_def.h"
#include "rtos_timer_interface.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#ifndef NATIVE_TEST
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "hardware_config.h"

extern ADC_HandleTypeDef s_hadc1;
extern UART_HandleTypeDef huart1;
static PlayerContext s_player;
static Timeout s_confirm_timeout;
static Ticker s_second_ticker;
static SemaphoreHandle_t s_log_mutex = NULL;

static void app_log(const char* fmt, ...) {
    char buf[96];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (s_log_mutex) {
        xSemaphoreTake(s_log_mutex, portMAX_DELAY);
    }
    HAL_UART_Transmit(&huart1, (uint8_t*)buf, (uint16_t)strlen(buf), HAL_MAX_DELAY);
    if (s_log_mutex) {
        xSemaphoreGive(s_log_mutex);
    }
}

/* Two consecutive stable samples at 20 ms = 40 ms debounce. */
typedef struct {
    bool stable;
    uint8_t count;
} DebouncedButton;

static bool debounce_update(DebouncedButton* button, bool raw) {
    if (raw == button->stable) {
        button->count = 0;
    } else if (++button->count >= 2) {
        button->stable = raw;
        button->count = 0;
    }
    return button->stable;
}

static void set_rgb_leds(PlayerState state) {
    switch (state) {
        case PLAYER_STATE_PLAYING:
            // Blue LED ON
            HAL_GPIO_WritePin(LED_RED_PORT, LED_RED_PIN, GPIO_PIN_RESET);
            HAL_GPIO_WritePin(LED_GREEN_PORT, LED_GREEN_PIN, GPIO_PIN_RESET);
            HAL_GPIO_WritePin(LED_BLUE_PORT, LED_BLUE_PIN, GPIO_PIN_SET);
            break;

        case PLAYER_STATE_PAUSED:
            // Red LED ON
            HAL_GPIO_WritePin(LED_RED_PORT, LED_RED_PIN, GPIO_PIN_SET);
            HAL_GPIO_WritePin(LED_GREEN_PORT, LED_GREEN_PIN, GPIO_PIN_RESET);
            HAL_GPIO_WritePin(LED_BLUE_PORT, LED_BLUE_PIN, GPIO_PIN_RESET);
            break;

        case PLAYER_STATE_CONFIRMING:
            // Green LED ON
            HAL_GPIO_WritePin(LED_RED_PORT, LED_RED_PIN, GPIO_PIN_RESET);
            HAL_GPIO_WritePin(LED_GREEN_PORT, LED_GREEN_PIN, GPIO_PIN_SET);
            HAL_GPIO_WritePin(LED_BLUE_PORT, LED_BLUE_PIN, GPIO_PIN_RESET);
            break;

        case PLAYER_STATE_STOPPED:
        default:
            HAL_GPIO_WritePin(LED_RED_PORT, LED_RED_PIN, GPIO_PIN_RESET);
            HAL_GPIO_WritePin(LED_GREEN_PORT, LED_GREEN_PIN, GPIO_PIN_RESET);
            HAL_GPIO_WritePin(LED_BLUE_PORT, LED_BLUE_PIN, GPIO_PIN_RESET);
            break;
    }
}

static void on_confirm_timeout_cb(void) {
    s_second_ticker.detach();
    /* Serialize with polling_buttons: this runs in the timer service task */
    taskENTER_CRITICAL();
    player_handle_event(&s_player, PLAYER_EVENT_CONFIRM_TIMEOUT, 0);
    taskEXIT_CRITICAL();
}

static void on_second_tick_cb(void) {
    taskENTER_CRITICAL();
    player_tick_second(&s_player);
    taskEXIT_CRITICAL();
}

void update_lcd_leds_thread(void *pvParameters) {
    (void)pvParameters;

    PlayerState prev_state = (PlayerState)0xFF;
    char hdr[31];
    char l_status[31];
    char l_song[31];
    char l_comp[31];
    char l_vol[31];
    char l_hint[31];

    uint16_t hdr_color = LCD_COLOR_CYAN;
    uint16_t status_color = LCD_COLOR_WHITE;
    uint16_t song_color = LCD_COLOR_WHITE;
    uint16_t comp_color = LCD_COLOR_GRAY;
    uint16_t vol_color = LCD_COLOR_CYAN;
    uint16_t hint_color = LCD_COLOR_DARKGRAY;

    for (;;) {
        PlayerState state = player_get_state(&s_player);
        set_rgb_leds(state);

        uint8_t curr_idx = player_get_current_song(&s_player);
        const Song* curr_song = get_song(curr_idx);

        if (state != prev_state) {
            lcd_clear();
            prev_state = state;
        }

        switch (state) {
            case PLAYER_STATE_CONFIRMING: {
                uint8_t cand_idx = player_get_candidate_song(&s_player);
                const Song* cand_song = get_song(cand_idx);
                uint8_t cd = player_get_countdown(&s_player);

                snprintf(hdr, sizeof(hdr), "%-30.30s", "     >> CHANGE SONG? <<");
                snprintf(l_status, sizeof(l_status), "%-30.30s", "     Candidate Song:");
                snprintf(l_song, sizeof(l_song), "%-30.30s", cand_song ? cand_song->name1 : "");
                char cd_buf[32];
                snprintf(cd_buf, sizeof(cd_buf), "Confirm in: %ds", cd);
                snprintf(l_comp, sizeof(l_comp), "%-30.30s", cd_buf);
                snprintf(l_vol, sizeof(l_vol), "%-30.30s", "Press BTN1 to OK");
                snprintf(l_hint, sizeof(l_hint), "%-30.30s", "USER Button = Cancel");

                hdr_color = LCD_COLOR_GREEN;
                status_color = LCD_COLOR_YELLOW;
                song_color = LCD_COLOR_WHITE;
                comp_color = LCD_COLOR_YELLOW;
                vol_color = LCD_COLOR_GREEN;
                hint_color = LCD_COLOR_DARKGRAY;
                break;
            }

            case PLAYER_STATE_PLAYING: {
                uint8_t vol = volume_get_level();
                char bar[11];
                int filled = (vol + 5) / 10;
                for (int i = 0; i < 10; i++) bar[i] = (i < filled) ? '=' : ' ';
                bar[10] = '\0';
                char vol_buf[32];
                snprintf(vol_buf, sizeof(vol_buf), "Vol: [%s] %3d%%", bar, vol);

                snprintf(hdr, sizeof(hdr), "%-30.30s", "      == MP3 PLAYER ==");
                snprintf(l_status, sizeof(l_status), "%-30.30s", "       State: PLAYING");
                snprintf(l_song, sizeof(l_song), "%-30.30s", curr_song ? curr_song->name1 : "");
                snprintf(l_comp, sizeof(l_comp), "%-30.30s", curr_song ? curr_song->name2 : "");
                snprintf(l_vol, sizeof(l_vol), "%-30.30s", vol_buf);
                snprintf(l_hint, sizeof(l_hint), "%-30.30s", "USER=Pause | BTN1=Select");

                hdr_color = LCD_COLOR_CYAN;
                status_color = LCD_COLOR_GREEN;
                song_color = LCD_COLOR_WHITE;
                comp_color = LCD_COLOR_GRAY;
                vol_color = LCD_COLOR_CYAN;
                hint_color = LCD_COLOR_DARKGRAY;
                break;
            }

            case PLAYER_STATE_PAUSED: {
                uint8_t vol = volume_get_level();
                char bar[11];
                int filled = (vol + 5) / 10;
                for (int i = 0; i < 10; i++) bar[i] = (i < filled) ? '=' : ' ';
                bar[10] = '\0';
                char vol_buf[32];
                snprintf(vol_buf, sizeof(vol_buf), "Vol: [%s] %3d%%", bar, vol);

                snprintf(hdr, sizeof(hdr), "%-30.30s", "      == MP3 PLAYER ==");
                snprintf(l_status, sizeof(l_status), "%-30.30s", "       State: PAUSED");
                snprintf(l_song, sizeof(l_song), "%-30.30s", curr_song ? curr_song->name1 : "");
                snprintf(l_comp, sizeof(l_comp), "%-30.30s", curr_song ? curr_song->name2 : "");
                snprintf(l_vol, sizeof(l_vol), "%-30.30s", vol_buf);
                snprintf(l_hint, sizeof(l_hint), "%-30.30s", "USER=Resume | BTN1=Select");

                hdr_color = LCD_COLOR_RED;
                status_color = LCD_COLOR_RED;
                song_color = LCD_COLOR_WHITE;
                comp_color = LCD_COLOR_GRAY;
                vol_color = LCD_COLOR_YELLOW;
                hint_color = LCD_COLOR_DARKGRAY;
                break;
            }

            case PLAYER_STATE_STOPPED:
            default: {
                uint8_t vol = volume_get_level();
                char bar[11];
                int filled = (vol + 5) / 10;
                for (int i = 0; i < 10; i++) bar[i] = (i < filled) ? '=' : ' ';
                bar[10] = '\0';
                char vol_buf[32];
                snprintf(vol_buf, sizeof(vol_buf), "Vol: [%s] %3d%%", bar, vol);

                snprintf(hdr, sizeof(hdr), "%-30.30s", "      == MP3 PLAYER ==");
                snprintf(l_status, sizeof(l_status), "%-30.30s", "       State: STOPPED");
                snprintf(l_song, sizeof(l_song), "%-30.30s", "Press USER Button to Play");
                snprintf(l_comp, sizeof(l_comp), "%-30.30s", "Buttons 2-4: Song Binary");
                snprintf(l_vol, sizeof(l_vol), "%-30.30s", vol_buf);
                snprintf(l_hint, sizeof(l_hint), "%-30.30s", "Button 1: Select Candidate");

                hdr_color = LCD_COLOR_YELLOW;
                status_color = LCD_COLOR_GRAY;
                song_color = LCD_COLOR_WHITE;
                comp_color = LCD_COLOR_GRAY;
                vol_color = LCD_COLOR_YELLOW;
                hint_color = LCD_COLOR_DARKGRAY;
                break;
            }
        }

        // Draw full screen layout with mutex protection
        lcd_draw_string(0, 20, hdr, hdr_color, LCD_COLOR_BLACK);
        lcd_draw_string(0, 50, l_status, status_color, LCD_COLOR_BLACK);
        lcd_draw_string(0, 85, l_song, song_color, LCD_COLOR_BLACK);
        lcd_draw_string(0, 120, l_comp, comp_color, LCD_COLOR_BLACK);
        lcd_draw_string(0, 160, l_vol, vol_color, LCD_COLOR_BLACK);
        lcd_draw_string(0, 200, l_hint, hint_color, LCD_COLOR_BLACK);

        // Cooperative scheduling delay
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void polling_buttons(void *pvParameters) {
    (void)pvParameters;

    player_init(&s_player);

    /* Start the debounce state from the pins so a key held at boot does not
     * synthesize a press event. */
    DebouncedButton btn1_db = {
        (HAL_GPIO_ReadPin(BTN1_PORT, BTN1_PIN) == GPIO_PIN_RESET) ||
        (HAL_GPIO_ReadPin(ONBOARD_BTN1_PORT, ONBOARD_BTN1_PIN) == GPIO_PIN_RESET), 0};
    DebouncedButton btn2_db = {
        (HAL_GPIO_ReadPin(BTN2_PORT, BTN2_PIN) == GPIO_PIN_RESET) ||
        (HAL_GPIO_ReadPin(ONBOARD_BTN2_PORT, ONBOARD_BTN2_PIN) == GPIO_PIN_RESET), 0};
    DebouncedButton btn3_db = {
        (HAL_GPIO_ReadPin(BTN3_PORT, BTN3_PIN) == GPIO_PIN_RESET) ||
        (HAL_GPIO_ReadPin(ONBOARD_BTN3_PORT, ONBOARD_BTN3_PIN) == GPIO_PIN_RESET), 0};
    DebouncedButton btn4_db = {
        (HAL_GPIO_ReadPin(BTN4_PORT, BTN4_PIN) == GPIO_PIN_RESET) ||
        (HAL_GPIO_ReadPin(ONBOARD_BTN4_PORT, ONBOARD_BTN4_PIN) == GPIO_PIN_RESET), 0};
    DebouncedButton user_db = {(HAL_GPIO_ReadPin(USER_BTN_PORT, USER_BTN_PIN) == GPIO_PIN_RESET), 0};

    bool prev_btn1 = btn1_db.stable;
    bool prev_user = user_db.stable;

    /* Create after the scheduler starts; FreeRTOS mutex creation before
     * vTaskStartScheduler() leaves uxCriticalNesting uninitialized. */
    if (!s_log_mutex) {
        s_log_mutex = xSemaphoreCreateMutex();
    }

    app_log("[APP] polling started\r\n");

    for (;;) {
        /* Active-low selection inputs: external P2 buttons or on-board keys. */
        bool btn1_pressed = debounce_update(&btn1_db,
            (HAL_GPIO_ReadPin(BTN1_PORT, BTN1_PIN) == GPIO_PIN_RESET) ||
            (HAL_GPIO_ReadPin(ONBOARD_BTN1_PORT, ONBOARD_BTN1_PIN) == GPIO_PIN_RESET));
        bool btn2_val = debounce_update(&btn2_db,
            (HAL_GPIO_ReadPin(BTN2_PORT, BTN2_PIN) == GPIO_PIN_RESET) ||
            (HAL_GPIO_ReadPin(ONBOARD_BTN2_PORT, ONBOARD_BTN2_PIN) == GPIO_PIN_RESET));
        bool btn3_val = debounce_update(&btn3_db,
            (HAL_GPIO_ReadPin(BTN3_PORT, BTN3_PIN) == GPIO_PIN_RESET) ||
            (HAL_GPIO_ReadPin(ONBOARD_BTN3_PORT, ONBOARD_BTN3_PIN) == GPIO_PIN_RESET));
        bool btn4_val = debounce_update(&btn4_db,
            (HAL_GPIO_ReadPin(BTN4_PORT, BTN4_PIN) == GPIO_PIN_RESET) ||
            (HAL_GPIO_ReadPin(ONBOARD_BTN4_PORT, ONBOARD_BTN4_PIN) == GPIO_PIN_RESET));

        /* External USER on PA0 (P2 pin 12) is active-low to GND. */
        bool user_pressed = debounce_update(&user_db,
            HAL_GPIO_ReadPin(USER_BTN_PORT, USER_BTN_PIN) == GPIO_PIN_RESET);

        // Detect user button rising edge
        if (user_pressed && !prev_user) {
            PlayerState prev;
            PlayerState curr;
            taskENTER_CRITICAL();
            prev = player_get_state(&s_player);
            player_handle_event(&s_player, PLAYER_EVENT_USER_BTN, 0);
            curr = player_get_state(&s_player);
            taskEXIT_CRITICAL();

            bool cancelled = (prev == PLAYER_STATE_CONFIRMING && curr != PLAYER_STATE_CONFIRMING);
            if (cancelled) {
                // Selection cancelled: stop the 5s timers immediately
                app_log("[BTN] cancel\r\n");
                s_confirm_timeout.detach();
                s_second_ticker.detach();
            } else if (curr == PLAYER_STATE_PLAYING) {
                if (prev == PLAYER_STATE_STOPPED) {
                    app_log("[BTN] play %u\r\n", (unsigned)player_get_current_song(&s_player));
                    audio_engine_play_song(player_get_current_song(&s_player));
                } else {
                    app_log("[BTN] resume\r\n");
                    audio_engine_resume();
                }
            } else if (curr == PLAYER_STATE_PAUSED) {
                app_log("[BTN] pause\r\n");
                audio_engine_pause();
            }
        }
        prev_user = user_pressed;

        // Detect button 1 rising edge
        if (btn1_pressed && !prev_btn1) {
            PlayerState state;
            uint8_t confirmed_idx = 0;
            taskENTER_CRITICAL();
            state = player_get_state(&s_player);
            if (state == PLAYER_STATE_CONFIRMING) {
                player_handle_event(&s_player, PLAYER_EVENT_BTN1_CONFIRM, 0);
                confirmed_idx = player_get_current_song(&s_player);
            } else {
                // Select candidate song using binary buttons 2-4
                // (btn*_val are already "pressed" booleans, active-low inputs)
                uint8_t cand_idx = decode_binary_buttons(btn2_val, btn3_val, btn4_val);
                player_handle_event(&s_player, PLAYER_EVENT_BTN1_SELECT, cand_idx);
                app_log("[BTN] select %u\r\n", (unsigned)cand_idx);
            }
            taskEXIT_CRITICAL();

            if (state == PLAYER_STATE_CONFIRMING) {
                // Confirm selection: stop timers, then play the confirmed song
                app_log("[BTN] confirm %u\r\n", (unsigned)confirmed_idx);
                s_confirm_timeout.detach();
                s_second_ticker.detach();
                audio_engine_play_song(confirmed_idx);
            } else {
                // Start 5-second countdown (Timeout) and 1-second display ticker
                s_confirm_timeout.attach(on_confirm_timeout_cb, 5.0f);
                s_second_ticker.attach(on_second_tick_cb, 1.0f);
            }
        }
        prev_btn1 = btn1_pressed;

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void adjust_volume(void *pvParameters) {
    (void)pvParameters;

    uint8_t filtered_vol = 0;
    bool have_filter = false;
    uint8_t last_logged = 0xFF;
    uint8_t stable_candidate = 0;
    uint8_t stable_count = 0;

    for (;;) {
        /* Median of 8 conversions rejects spikes; EMA smooths the result. */
        uint16_t samples[8];
        uint8_t count = 0;
        for (int i = 0; i < 8; i++) {
            HAL_ADC_Start(&s_hadc1);
            if (HAL_ADC_PollForConversion(&s_hadc1, 10) == HAL_OK) {
                samples[count++] = (uint16_t)HAL_ADC_GetValue(&s_hadc1);
            }
            HAL_ADC_Stop(&s_hadc1);
        }

        if (count > 0) {
            for (uint8_t i = 1; i < count; i++) {
                uint16_t key = samples[i];
                uint8_t j = i;
                while (j > 0 && samples[j - 1] > key) {
                    samples[j] = samples[j - 1];
                    j--;
                }
                samples[j] = key;
            }
            uint16_t median = samples[count / 2];
            uint8_t vol = scale_adc_to_volume(median);

            if (!have_filter) {
                filtered_vol = vol;
                have_filter = true;
            } else {
                filtered_vol = (uint8_t)(((uint16_t)filtered_vol * 7 + vol + 4) / 8);
            }
            audio_engine_set_volume(filtered_vol);

            if (filtered_vol == stable_candidate) {
                if (stable_count < 255) stable_count++;
            } else {
                stable_candidate = filtered_vol;
                stable_count = 0;
            }

            bool stable = (stable_count >= 3);
            bool changed = (last_logged == 0xFF) ||
                           (stable_candidate > (uint8_t)(last_logged + 2)) ||
                           ((uint8_t)(stable_candidate + 2) < last_logged);
            if (stable && changed) {
                app_log("[VOL] %u%%\r\n", (unsigned)stable_candidate);
                last_logged = stable_candidate;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

#else

/* Native test implementations */
void update_lcd_leds_thread(void *pvParameters) { (void)pvParameters; }
void polling_buttons(void *pvParameters) { (void)pvParameters; }
void adjust_volume(void *pvParameters) { (void)pvParameters; }

#endif
