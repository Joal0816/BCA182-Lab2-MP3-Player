# Laboratory Activity 2 — Personal MP3 Player

**Course:** BCA 182 Embedded Systems Programming  
**Platform:** RT-Thread RT-Spark, STM32F407ZGT6  
**Firmware:** STM32Cube HAL + FreeRTOS + PlatformIO

## 1. Objective

Build an eight-song player with four selection buttons, a five-second
confirmation window, LCD status, RGB state LEDs, UART instructions,
potentiometer volume, and three FreeRTOS threads.

## 2. Architecture

- `polling_buttons` debounces B1–B4 and USER, decodes B2–B4 as a 3-bit song
  index, and drives the player state machine.
- `update_lcd_leds_thread` renders the LCD under a recursive mutex and maps
  PLAYING/PAUSED/CONFIRMING/STOPPED to blue/red/green/off LEDs.
- `adjust_volume` samples ADC1/PA1, filters the result, and updates the PWM
  gain.
- A FreeRTOS one-shot `Timeout` implements the five-second confirmation; a
  periodic `Ticker` advances the note sequencer.
- The idle hook enters `__WFI()`; USART1 prints the control instructions at
  boot.

## 3. Wiring and pin map

| Signal | Pin | Notes |
|---|---|---|
| B1 select/confirm | PG0 or on-board LEFT PC0 | Active-low, internal pull-up |
| B2 bit 2 | PG1 or on-board DOWN PC1 | Active-low |
| B3 bit 1 | PG2 or on-board UP PC5 | Active-low |
| B4 bit 0 | PG3 or on-board RIGHT PC4 | Active-low |
| USER play/pause | PA0 | Active-low to GND, internal pull-up |
| Volume | PA1 | ADC1 channel 1, 10 kΩ potentiometer |
| Red / green / blue LEDs | PG5 / PG6 / PG7 | Active-high, 330 Ω to GND |
| Speaker | PB6 | TIM4 channel 1 PWM, 100 Ω + speaker |
| LCD | FSMC 8080 | 240×240 ST7789 |
| UART | PA9/PA10 | USART1 115200 8N1 |

![Wiring](wiring.png)

## 4. Song selection

B2–B4 form a binary index 000–111, selecting the eight songs in
`song_def.h`: Fur Elise, Canon in D, Minuet in G, Turkish March, Nocturne in
E-flat, Waltz No. 2, Nocturne in C-sharp, and Symphony No. 40. B1 selects the
candidate; a second B1 press within five seconds confirms and starts playback.
Timeout restores the previous state.

## 5. Verification

| Check | Result |
|---|---|
| `pio run -e black_f407zg` | PASS; 37,152 B flash, 41,924 B RAM |
| `pio test -e native` | PASS; 18/18 tests |
| `pio check -e black_f407zg --severity high --severity medium` | PASS; no defects |

The tests cover binary decoding, song metadata, volume scaling, and the
PLAYING/PAUSED/CONFIRMING/STOPPED state machine.

## 6. Deviations and pending hardware evidence

- Audio uses the PB6 PWM tone path, not the ES8388 codec/3.5 mm jack. The PWM
  path is documented in the README; instructor approval or an ES8388 port is
  still required if the jack is mandatory.
- The code supports external B1–B4 on PG0–PG3 and an external USER button on
  PA0, but the on-board keys can substitute during bench testing. The graded
  demo should use the external buttons, RGB LEDs, potentiometer, and speaker.
- Hardware checks in the README (audio, LCD, volume, LEDs, timeout) remain to
  be observed on the RT-Spark board. No hardware result is claimed here.
