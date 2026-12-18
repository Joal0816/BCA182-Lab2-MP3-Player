#include "app_tasks.h"
#include "player_state.h"
#include "button_decoder.h"
#include "volume_control.h"
#include "audio_engine.h"
#include "lcd_driver.h"
#include "led_matrix.h"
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

/* Set by the timeout timer callback; polling_buttons performs timer cleanup
 * from task context instead of calling timer APIs inside a timer callback. */
static volatile bool s_confirm_timeout_fired = false;

/* Live binary-selection preview shared from polling_buttons to the UI task. */
static volatile uint8_t s_preview_idx = 0;
static volatile bool s_preview_active = false;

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
    /* Serialize with polling_buttons: this runs in the timer service task */
    taskENTER_CRITICAL();
    player_handle_event(&s_player, PLAYER_EVENT_CONFIRM_TIMEOUT, 0);
    taskEXIT_CRITICAL();
    s_confirm_timeout_fired = true;
}

static void on_second_tick_cb(void) {
    taskENTER_CRITICAL();
    player_tick_second(&s_player);
    taskEXIT_CRITICAL();
}

/* ---- Modern playlist LCD UI layout ------------------------------------- */
#define PLAYLIST_X      12
#define PLAYLIST_W      216
#define PLAYLIST_Y0     38
#define PLAYLIST_STEP   18
#define MINI_X          10
#define MINI_Y          184
#define MINI_W          220
#define MINI_H          52
#define MINI_BAR_X      20
#define MINI_BAR_Y      226
#define MINI_BAR_W      200
#define MINI_BAR_H      6

static void ui_draw_countdown_bar(uint8_t countdown) {
    lcd_fill_round_rect(MINI_BAR_X, MINI_BAR_Y, MINI_BAR_W, MINI_BAR_H, 3, UI_SURFACE2);
    if (countdown > 5) countdown = 5;
    if (countdown > 0) {
        uint16_t w = (uint16_t)((MINI_BAR_W * (uint32_t)countdown) / 5u);
        lcd_fill_round_rect(MINI_BAR_X, MINI_BAR_Y, w, MINI_BAR_H, 3, UI_GREEN);
    }
}

static void ui_update_countdown(uint8_t countdown) {
    char msg[32];
    lcd_fill_rect(20, 208, 200, 16, UI_SURFACE);
    snprintf(msg, sizeof(msg), "%us  B1:OK  USER:Cancel", (unsigned)countdown);
    lcd_draw_string(20, 208, msg, UI_AMBER, UI_SURFACE);
    ui_draw_countdown_bar(countdown);
}

static void ui_draw_volume(uint8_t vol) {
    if (vol > 100) vol = 100;
    char pct[8];
    snprintf(pct, sizeof(pct), "%3u%%", (unsigned)vol);

    lcd_fill_round_rect(MINI_BAR_X, MINI_BAR_Y, MINI_BAR_W, MINI_BAR_H, 3, UI_SURFACE2);
    if (vol > 0) {
        uint16_t w = (uint16_t)((MINI_BAR_W * (uint32_t)vol) / 100u);
        if (w < 2) w = 2;
        lcd_fill_round_rect(MINI_BAR_X, MINI_BAR_Y, w, MINI_BAR_H, 3, UI_ACCENT);
    }
    lcd_draw_string(188, 208, pct, UI_ACCENT, UI_SURFACE);
}

static void ui_draw_header(PlayerState state) {
    const char* chip;
    uint16_t chip_color;
    switch (state) {
        case PLAYER_STATE_PLAYING:    chip = "PLAYING"; chip_color = UI_GREEN; break;
        case PLAYER_STATE_PAUSED:     chip = "PAUSED";  chip_color = UI_RED;   break;
        case PLAYER_STATE_CONFIRMING: chip = "SELECT";  chip_color = UI_AMBER; break;
        case PLAYER_STATE_STOPPED:
        default:                      chip = "READY";   chip_color = UI_BLUE;  break;
    }

    lcd_fill_round_rect(14, 12, 4, 12, 2, UI_ACCENT);
    lcd_draw_string(24, 10, "PLAYLIST", UI_TEXT, UI_BG);

    lcd_fill_round_rect(150, 8, 76, 20, 10, chip_color);
    uint16_t tw = (uint16_t)strlen(chip) * 8u;
    lcd_draw_string((uint16_t)(150 + (76 - tw) / 2), 10, chip, UI_CHIP_TEXT, chip_color);
    lcd_fill_rect(14, 34, 212, 1, UI_SURFACE2);
}

static const uint8_t s_eq_heights[4][3] = {
    {5, 11, 7},
    {9, 5, 11},
    {11, 8, 4},
    {6, 11, 9}
};

static void ui_draw_play_icon(uint16_t x, uint16_t y, uint16_t color) {
    /* Right-pointing triangle, 11 px wide x 12 px tall. */
    for (uint16_t r = 0; r < 12; r++) {
        uint16_t w = (r < 6) ? (uint16_t)(1 + 2 * r) : (uint16_t)(1 + 2 * (11 - r));
        lcd_fill_rect((uint16_t)(x + (11 - w) / 2), (uint16_t)(y + r), w, 1, color);
    }
}

static void ui_draw_eq_icon(uint16_t x, uint16_t y, uint16_t color, uint8_t frame) {
    frame &= 3u;
    for (uint8_t i = 0; i < 3u; i++) {
        uint8_t h = s_eq_heights[frame][i];
        lcd_fill_round_rect((uint16_t)(x + i * 5u), (uint16_t)(y + 13u - h),
                            3, h, 1, color);
    }
}

static void ui_update_eq_icon(uint8_t index, uint8_t frame) {
    uint16_t row_y = (uint16_t)(PLAYLIST_Y0 + index * PLAYLIST_STEP);
    lcd_fill_rect(208, (uint16_t)(row_y + 1), 18, 14, UI_SURFACE);
    ui_draw_eq_icon(210, row_y, UI_ACCENT, frame);
}

static void ui_draw_pause_icon(uint16_t x, uint16_t y, uint16_t color) {
    lcd_fill_round_rect(x,     (uint16_t)(y + 2), 4, 11, 1, color);
    lcd_fill_round_rect(x + 7, (uint16_t)(y + 2), 4, 11, 1, color);
}

static void ui_draw_row(uint8_t index, const Song* song, bool is_current,
                        bool is_candidate, bool is_preview, PlayerState state,
                        uint8_t eq_frame) {
    uint16_t row_y = (uint16_t)(PLAYLIST_Y0 + index * PLAYLIST_STEP);
    uint16_t num_color = UI_MUTED;
    uint16_t title_color = UI_TEXT_DIM;
    uint16_t bg = UI_BG;

    if (is_candidate) {
        bg = UI_SELECTED;
        lcd_fill_round_rect(PLAYLIST_X, (uint16_t)(row_y - 1), PLAYLIST_W, PLAYLIST_STEP, 8, bg);
        lcd_fill_round_rect(PLAYLIST_X + 2, (uint16_t)(row_y + 1), 3, 14, 1, UI_GREEN);
        num_color = UI_GREEN;
        title_color = UI_TEXT;
    } else if (is_current) {
        bg = UI_SURFACE;
        lcd_fill_round_rect(PLAYLIST_X, (uint16_t)(row_y - 1), PLAYLIST_W, PLAYLIST_STEP, 8, bg);
        uint16_t bar_color = is_preview ? UI_AMBER : UI_ACCENT;
        lcd_fill_round_rect(PLAYLIST_X + 2, (uint16_t)(row_y + 1), 3, 14, 1, bar_color);
        num_color = is_preview ? UI_AMBER : UI_ACCENT;
        title_color = UI_TEXT;
    } else if (is_preview) {
        bg = UI_PREVIEW_BG;
        lcd_fill_round_rect(PLAYLIST_X, (uint16_t)(row_y - 1), PLAYLIST_W, PLAYLIST_STEP, 8, bg);
        lcd_fill_round_rect(PLAYLIST_X + 2, (uint16_t)(row_y + 1), 3, 14, 1, UI_AMBER);
        num_color = UI_AMBER;
        title_color = UI_TEXT;
    }

    char num[4];
    snprintf(num, sizeof(num), "%02u", (unsigned)(index + 1u));
    lcd_draw_string(22, row_y, num, num_color, bg);
    lcd_draw_string(42, row_y, (song && song->name1) ? song->name1 : "", title_color, bg);

    if (is_candidate) {
        lcd_fill_circle(216, (uint16_t)(row_y + 8), 4, UI_GREEN);
    } else if (is_current) {
        if (state == PLAYER_STATE_PLAYING) {
            ui_draw_eq_icon(210, row_y, UI_ACCENT, eq_frame);
        } else if (state == PLAYER_STATE_PAUSED) {
            ui_draw_pause_icon(211, row_y, UI_RED);
        } else {
            ui_draw_play_icon(211, (uint16_t)(row_y + 2), UI_ACCENT);
        }
    } else if (is_preview) {
        if (state == PLAYER_STATE_STOPPED) {
            ui_draw_play_icon(211, (uint16_t)(row_y + 2), UI_AMBER);
        } else {
            lcd_fill_circle(216, (uint16_t)(row_y + 8), 4, UI_AMBER);
        }
    }
}

static void ui_draw_mini(PlayerState state, const Song* song, uint8_t volume,
                         uint8_t countdown, bool preview_active,
                         uint8_t preview_idx) {
    lcd_fill_round_rect(MINI_X, MINI_Y, MINI_W, MINI_H, 10, UI_SURFACE);
    lcd_draw_string(20, 190, (song && song->name1) ? song->name1 : "", UI_TEXT, UI_SURFACE);

    if (state == PLAYER_STATE_CONFIRMING) {
        char msg[32];
        snprintf(msg, sizeof(msg), "%us  B1:OK  USER:Cancel", (unsigned)countdown);
        lcd_draw_string(20, 208, msg, UI_AMBER, UI_SURFACE);
        ui_draw_countdown_bar(countdown);
    } else {
        if (preview_active) {
            char msg[32];
            snprintf(msg, sizeof(msg), "B1: select #%u (%u%u%u)",
                     (unsigned)(preview_idx + 1u),
                     (unsigned)((preview_idx >> 2) & 1u),
                     (unsigned)((preview_idx >> 1) & 1u),
                     (unsigned)(preview_idx & 1u));
            lcd_draw_string(20, 208, msg, UI_AMBER, UI_SURFACE);
        } else {
            lcd_draw_string(20, 208, (song && song->name2) ? song->name2 : "",
                            UI_MUTED, UI_SURFACE);
        }
        ui_draw_volume(volume);
    }
}

static void ui_draw_full(PlayerState state, uint8_t curr_idx, uint8_t cand_idx,
                         uint8_t volume, uint8_t countdown, bool preview_active,
                         uint8_t preview_idx, uint8_t eq_frame) {
    lcd_clear_screen(UI_BG);
    ui_draw_header(state);

    bool confirming = (state == PLAYER_STATE_CONFIRMING);
    bool stopped = (state == PLAYER_STATE_STOPPED);
    for (uint8_t i = 0; i < NUM_SONGS && i < 8; i++) {
        bool is_candidate = confirming && (i == cand_idx);
        bool is_current = !confirming && !stopped && (i == curr_idx);
        bool is_selected = !confirming && (stopped ? (i == preview_idx)
                                                   : (preview_active && (i == preview_idx)));
        ui_draw_row(i, get_song(i), is_current, is_candidate, is_selected, state, eq_frame);
    }

    uint8_t shown_idx;
    if (confirming) {
        shown_idx = cand_idx;
    } else if (stopped) {
        shown_idx = preview_idx;
    } else {
        shown_idx = curr_idx;
    }
    bool hint_active = !confirming && (preview_active || (stopped && preview_idx != curr_idx));
    ui_draw_mini(state, get_song(shown_idx), volume, countdown, hint_active, preview_idx);
}

static void ui_update_matrix(PlayerState state, uint8_t curr_idx, uint8_t cand_idx,
                             bool preview_active, uint8_t preview_idx) {
    static const uint8_t palette[8][3] = {
        {  0, 170, 255}, /* Fur Elise          */
        {150,  80, 255}, /* Canon In D         */
        {  0, 200, 120}, /* Minuet in G major  */
        {255, 150,   0}, /* Turkish March      */
        { 40,  90, 255}, /* Nocturne in E-flat */
        {255,  60, 180}, /* Waltz No. 2        */
        {  0, 200, 210}, /* Nocturne in C-sharp*/
        {255,  70,  50}  /* Symphony No. 40    */
    };
    static uint8_t last_r = 0xFF;
    static uint8_t last_g = 0xFF;
    static uint8_t last_b = 0xFF;

    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    if (state == PLAYER_STATE_PAUSED) {
        r = 170;
    } else {
        uint8_t idx;
        if (state == PLAYER_STATE_CONFIRMING) {
            idx = cand_idx;
        } else if (preview_active) {
            idx = preview_idx;
        } else {
            idx = curr_idx;
        }
        if (idx >= 8u) idx = 7u;
        uint8_t scale = (state == PLAYER_STATE_STOPPED) ? 35u : 100u;
        r = (uint8_t)(((uint16_t)palette[idx][0] * scale) / 100u);
        g = (uint8_t)(((uint16_t)palette[idx][1] * scale) / 100u);
        b = (uint8_t)(((uint16_t)palette[idx][2] * scale) / 100u);
    }

    if (r != last_r || g != last_g || b != last_b) {
        last_r = r;
        last_g = g;
        last_b = b;
        led_matrix_show(r, g, b);
    }
}

void update_lcd_leds_thread(void *pvParameters) {
    (void)pvParameters;

    PlayerState prev_state = (PlayerState)0xFF;
    uint8_t prev_song = 0xFF;
    uint8_t prev_cand = 0xFF;
    uint8_t prev_cd = 0xFF;
    uint8_t prev_vol = 0xFF;
    bool prev_preview_active = false;
    uint8_t prev_preview_idx = 0xFF;
    uint8_t eq_frame = 0;

    for (;;) {
        PlayerState state;
        uint8_t curr_idx;
        uint8_t cand_idx;
        uint8_t cd;
        taskENTER_CRITICAL();
        state = player_get_state(&s_player);
        curr_idx = player_get_current_song(&s_player);
        cand_idx = player_get_candidate_song(&s_player);
        cd = player_get_countdown(&s_player);
        taskEXIT_CRITICAL();

        bool preview_active = s_preview_active;
        uint8_t preview_idx = s_preview_idx;
        uint8_t vol = volume_get_level();

        set_rgb_leds(state);
        ui_update_matrix(state, curr_idx, cand_idx, preview_active, preview_idx);

        bool is_confirming = (state == PLAYER_STATE_CONFIRMING);
        bool preview_changed = (preview_active != prev_preview_active) ||
                               (preview_active && (preview_idx != prev_preview_idx));
        bool full_redraw = (state != prev_state) ||
                           (curr_idx != prev_song) ||
                           (is_confirming && cand_idx != prev_cand) ||
                           preview_changed;

        if (full_redraw) {
            ui_draw_full(state, curr_idx, cand_idx, vol, cd,
                         preview_active, preview_idx, eq_frame);
        } else {
            if (is_confirming && cd != prev_cd) {
                ui_update_countdown(cd);
            }
            if (state == PLAYER_STATE_PLAYING) {
                eq_frame = (uint8_t)((eq_frame + 1u) & 3u);
                ui_update_eq_icon(curr_idx, eq_frame);
            }
            if (!is_confirming && vol != prev_vol) {
                ui_draw_volume(vol);
            }
        }

        prev_state = state;
        prev_song = curr_idx;
        prev_cand = cand_idx;
        prev_cd = cd;
        prev_vol = vol;
        prev_preview_active = preview_active;
        prev_preview_idx = preview_idx;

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
        (HAL_GPIO_ReadPin(BTN4_PORT, BTN4_PIN) == GPIO_PIN_RESET), 0};
    DebouncedButton user_db = {
        (HAL_GPIO_ReadPin(USER_BTN_PORT, USER_BTN_PIN) == GPIO_PIN_RESET) ||
        (HAL_GPIO_ReadPin(ONBOARD_USER_PORT, ONBOARD_USER_PIN) == GPIO_PIN_RESET), 0};

    bool prev_btn1 = btn1_db.stable;
    bool prev_user = user_db.stable;
    bool prev_b2 = btn2_db.stable;
    bool prev_b3 = btn3_db.stable;
    bool prev_b4 = btn4_db.stable;
    uint8_t cursor_idx = 0;
    bool suppress_nav = false;
    uint32_t last_confirm_ms = 0;

    /* Create after the scheduler starts; FreeRTOS mutex creation before
     * vTaskStartScheduler() leaves uxCriticalNesting uninitialized. */
    if (!s_log_mutex) {
        s_log_mutex = xSemaphoreCreateMutex();
    }

    uint8_t last_input_mask = 0xFF;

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
            HAL_GPIO_ReadPin(BTN4_PORT, BTN4_PIN) == GPIO_PIN_RESET);

        /* USER play/pause: on-board RIGHT (PC4) or external PA0 (P2 pin 12)
         * active-low to GND. */
        bool user_pressed = debounce_update(&user_db,
            (HAL_GPIO_ReadPin(USER_BTN_PORT, USER_BTN_PIN) == GPIO_PIN_RESET) ||
            (HAL_GPIO_ReadPin(ONBOARD_USER_PORT, ONBOARD_USER_PIN) == GPIO_PIN_RESET));

        /* Song selection supports both workflows:
         *  - Lab binary mode: hold B2-B4 combination while pressing B1; the
         *    held bits win while any of them is down.
         *  - Playlist mode: tap DOWN/RIGHT for next song, UP for previous
         *    song. The cursor persists until B1 selects it. */
        bool phys_active = btn2_val || btn3_val || btn4_val;
        uint8_t phys_bits = (btn2_val ? 0x04u : 0u) |
                            (btn3_val ? 0x02u : 0u) |
                            (btn4_val ? 0x01u : 0u);
        if (!phys_active) {
            suppress_nav = false;
        }
        PlayerState now_state = player_get_state(&s_player);
        if (!suppress_nav && now_state != PLAYER_STATE_CONFIRMING) {
            if (prev_b2 && !btn2_val) cursor_idx = (uint8_t)((cursor_idx + 1u) & 7u); /* DOWN = next */
            if (prev_b3 && !btn3_val) cursor_idx = (uint8_t)((cursor_idx + 7u) & 7u); /* UP = prev */
            if (prev_b4 && !btn4_val) cursor_idx = (uint8_t)((cursor_idx + 1u) & 7u); /* RIGHT = next */
        }
        prev_b2 = btn2_val;
        prev_b3 = btn3_val;
        prev_b4 = btn4_val;

        uint8_t sel_idx = phys_active ? phys_bits : cursor_idx;
        bool sel_active = phys_active || (cursor_idx != player_get_current_song(&s_player));
        if (sel_idx != s_preview_idx || sel_active != s_preview_active) {
            s_preview_idx = sel_idx;
            s_preview_active = sel_active;
        }

        /* Debounced input state logging: useful for hardware bring-up. */
        uint8_t input_mask = (btn1_pressed ? 0x01u : 0u) |
                             (btn2_val ? 0x02u : 0u) |
                             (btn3_val ? 0x04u : 0u) |
                             (btn4_val ? 0x08u : 0u) |
                             (user_pressed ? 0x10u : 0u);
        if (input_mask != last_input_mask) {
            last_input_mask = input_mask;
            app_log("[IN] B1=%u B2=%u B3=%u B4=%u U=%u\r\n",
                    (unsigned)btn1_pressed, (unsigned)btn2_val,
                    (unsigned)btn3_val, (unsigned)btn4_val, (unsigned)user_pressed);
        }

        // Detect user button rising edge
        if (user_pressed && !prev_user) {
            PlayerState prev;
            PlayerState curr;
            taskENTER_CRITICAL();
            prev = player_get_state(&s_player);
            if (prev == PLAYER_STATE_STOPPED) {
                /* USER from stopped plays the highlighted playlist song. */
                uint8_t want = phys_active ? phys_bits : cursor_idx;
                player_handle_event(&s_player, PLAYER_EVENT_BTN1_SELECT, want);
                player_handle_event(&s_player, PLAYER_EVENT_BTN1_CONFIRM, 0);
            } else {
                player_handle_event(&s_player, PLAYER_EVENT_USER_BTN, 0);
            }
            curr = player_get_state(&s_player);
            taskEXIT_CRITICAL();

            bool cancelled = (prev == PLAYER_STATE_CONFIRMING && curr != PLAYER_STATE_CONFIRMING);
            if (cancelled) {
                // Selection cancelled: stop the 5s timers immediately
                app_log("[BTN] cancel\r\n");
                s_confirm_timeout_fired = false;
                s_confirm_timeout.detach();
                s_second_ticker.detach();
            } else if (curr == PLAYER_STATE_PLAYING) {
                if (prev == PLAYER_STATE_STOPPED) {
                    uint8_t song_idx = player_get_current_song(&s_player);
                    cursor_idx = song_idx;
                    s_preview_idx = song_idx;
                    s_preview_active = false;
                    s_confirm_timeout_fired = false;
                    s_confirm_timeout.detach();
                    s_second_ticker.detach();
                    app_log("[BTN] play %u\r\n", (unsigned)song_idx);
                    audio_engine_play_song(song_idx);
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
            PlayerState pre_state = player_get_state(&s_player);
            bool confirmed_lockout = (pre_state != PLAYER_STATE_CONFIRMING) &&
                                     (last_confirm_ms != 0u) &&
                                     ((HAL_GetTick() - last_confirm_ms) < 400u);
            if (!confirmed_lockout) {
                PlayerState state;
                uint8_t confirmed_idx = 0;
                uint8_t select_idx = 0;
                taskENTER_CRITICAL();
                state = player_get_state(&s_player);
                if (state == PLAYER_STATE_CONFIRMING) {
                    player_handle_event(&s_player, PLAYER_EVENT_BTN1_CONFIRM, 0);
                    confirmed_idx = player_get_current_song(&s_player);
                } else {
                    // Physical held combo wins; otherwise playlist cursor.
                    select_idx = sel_idx;
                    player_handle_event(&s_player, PLAYER_EVENT_BTN1_SELECT, select_idx);
                }
                taskEXIT_CRITICAL();

                if (state == PLAYER_STATE_CONFIRMING) {
                    // Confirm selection: stop timers, then play the confirmed song
                    app_log("[BTN] confirm %u\r\n", (unsigned)confirmed_idx);
                    s_confirm_timeout_fired = false;
                    s_confirm_timeout.detach();
                    s_second_ticker.detach();
                    cursor_idx = confirmed_idx;
                    s_preview_idx = confirmed_idx;
                    s_preview_active = false;
                    last_confirm_ms = HAL_GetTick();
                    audio_engine_play_song(confirmed_idx);
                } else {
                    // Start 5-second countdown (Timeout) and 1-second display ticker
                    app_log("[BTN] select %u\r\n", (unsigned)select_idx);
                    suppress_nav = true;
                    s_preview_idx = select_idx;
                    s_preview_active = false;
                    s_confirm_timeout_fired = false;
                    s_confirm_timeout.attach(on_confirm_timeout_cb, 5.0f);
                    s_second_ticker.attach(on_second_tick_cb, 1.0f);
                }
            }
        }
        prev_btn1 = btn1_pressed;

        /* Clean up confirm timers from task context once CONFIRMING ends
         * (timeout fired, or 1-second countdown reached zero). */
        PlayerState cur_state;
        uint8_t cur_song;
        taskENTER_CRITICAL();
        cur_state = player_get_state(&s_player);
        cur_song = player_get_current_song(&s_player);
        taskEXIT_CRITICAL();
        if (cur_state != PLAYER_STATE_CONFIRMING) {
            if (s_confirm_timeout_fired ||
                s_confirm_timeout.is_active() || s_second_ticker.is_active()) {
                s_confirm_timeout_fired = false;
                s_confirm_timeout.detach();
                s_second_ticker.detach();
                cursor_idx = cur_song;
                s_preview_idx = cur_song;
                s_preview_active = false;
            }
        }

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
