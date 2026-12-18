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
  index when held with B1, also supports playlist cursor taps (DOWN next,
  UP previous), and drives the player state machine.
- `update_lcd_leds_thread` renders the playlist LCD under a recursive mutex
  (header state chip, 8-track list, live cursor/selection highlighting,
  animated equalizer bars while playing, mini-player with volume bar, and a
  countdown bar while confirming), maps PLAYING/PAUSED/CONFIRMING/STOPPED to
  blue/red/green/off external LEDs, and drives the onboard 19-LED matrix
  (per-song colors: dim stopped, full playing, red paused, candidate while
  confirming, live during binary preview).
- `adjust_volume` samples ADC1/PA1, filters the result, and updates the PWM
  gain.
- A FreeRTOS one-shot `Timeout` implements the five-second confirmation; a
  periodic `Ticker` advances the note sequencer (1 ms) and the countdown
  display (1 s).
- Audio output is TIM4 PWM on PB6, with an onboard PB0 active-buzzer onset
  tick as an audible fallback when no external speaker is attached; the
  buzzer tick duration scales with volume (1–25 ms).
- The idle hook enters `__WFI()`; USART1 prints the control instructions at
  boot and logs input/state events (`[IN]`, `[BTN]`, `[VOL]`, `[APP]`).

## 3. Wiring and pin map

| Signal | Pin | Notes |
|---|---|---|
| B1 select/confirm | PG0 or on-board LEFT PC0 | Active-low, internal pull-up |
| B2 bit 2 | PG1 or on-board DOWN PC1 | Active-low |
| B3 bit 1 | PG2 or on-board UP PC5 | Active-low |
| B4 bit 0 | PG3 | Active-low (external only) |
| USER play/pause | PA0 or on-board RIGHT PC4 | Active-low to GND, internal pull-up |
| Volume | PA1 | ADC1 channel 1, 10 kΩ potentiometer |
| Red / green / blue LEDs | PG5 / PG6 / PG7 | Active-high, 330 Ω to GND |
| Speaker | PB6 | TIM4 channel 1 PWM, 100 Ω + speaker |
| LCD | FSMC 8080 | 240×240 ST7789 |
| UART | PA9/PA10 | USART1 115200 8N1 |

![Wiring](wiring.svg)

## 4. Song selection

B2–B4 form a binary index 000–111, selecting the eight songs in
`song_def.h`: Fur Elise, Canon in D, Minuet in G, Turkish March, Nocturne in
E-flat, Waltz No. 2, Nocturne in C-sharp, and Symphony No. 40. Hold a B2–B4
combination while pressing B1 (lab procedure), or tap DOWN for next / UP for
previous to move the playlist cursor. B1 selects the highlighted candidate; a
second B1 press within five seconds confirms and starts playback. Timeout or
USER cancel restores the previous state. USER (PA0 or on-board RIGHT) plays
the highlighted song from stopped, pauses/resumes during playback.

## 5. Verification

| Check | Result |
|---|---|
| `pio run -e black_f407zg` | PASS; 39,908 B flash (3.8%), 41,944 B RAM (32.0%) |
| `pio test -e native` | PASS in earlier run (18/18); host `g++` missing in current shell |
| `pio check -e black_f407zg --severity high --severity medium` | PASS earlier; not rerun after UI updates |

The tests cover binary decoding, song metadata, volume scaling, and the
PLAYING/PAUSED/CONFIRMING/STOPPED state machine.

On-board bench check (2026-12-18, RT-Spark Spark-1 HW V1.1, COM7 UART):
- Bench demo video (cropped to board/breadboard, 49.6 s):
  `evidence/hardware/BCA182_Lab2_Demo_2026-12-18.mp4`. Shows the running
  board, breadboard with piezo/LEDs visible, button interaction, and LED
  state changes; the external piezo is visible but not demonstrated as
  producing sound.
- Firmware upload verified OK; boot banner, LCD init (`ID 0x81B3`), UART
  instructions, `[APP] polling started` observed.
- UART capture confirmed B1–B4 pin events (`[IN]`), B1 select/confirm
  (`[BTN] select`, `[BTN] confirm`), playlist cursor navigation, and that
  RIGHT (PC4) is wired as USER. Operator confirmed the updated controls and
  playback flow are working.
- Potentiometer on PA1 wired between 3.3V/GND with wiper to PA1; operator
  confirmed the LCD/UART volume percentage tracks rotation. Onboard buzzer
  onset pulse was made volume-scaled (1–25 ms) after bench testing showed
  the fixed-duration fallback did not audibly track volume; operator
  confirmed playback and volume behavior are working on the board.

## 6. Deviations and pending hardware evidence

- **Required hardware (Lab PDF §2/§3.1):** breadboard, 4 × 330 Ω, 4 external
  push buttons + 5 external push buttons total, 1 × 100 Ω, 10 kΩ
  potentiometer, ABI-001-RC speaker via the 3.5 mm jack, 3 external RGB
  LEDs, and the LCD. The on-board keys are a bench substitute, not the
  required external buttons.
- **Verified on the board:** LCD playlist UI, on-board keys
  (LEFT/DOWN/UP/RIGHT), B1 select/confirm, play/pause, UART logs,
  potentiometer volume % (PA1), volume-scaled buzzer fallback, external RGB
  LEDs wired on PG5/PG6/PG7 through 330 Ω (red paused indication confirmed),
  and PB6 PWM output confirmed by driving an LED from PB6.
- **Omitted / not verified:** external passive piezo produced no output in
  direct PB6/3.3 V tests, so the external speaker/piezo was omitted from the
  demo; external pushbuttons were omitted (on-board LEFT/DOWN/UP provide
  B1/B2/B3 and RIGHT provides USER play/pause; external B4 on PG3 is not
  wired; playlist taps reach all 8 songs); 5 s timeout visual revert; ES8388
  3.5 mm jack path (not implemented). Audio feedback in the demo comes from
  the onboard PB0 active buzzer (note-onset ticks).
- Audio uses the PB6 PWM tone path, not the ES8388 codec/3.5 mm jack. The PWM
  path is documented in the README; instructor approval or an ES8388 port is
  still required if the jack is mandatory. The PB0 onboard active buzzer is
  an audible fallback only (fixed pitch); a piezo/speaker on PB6 is needed
  for the melody.
- **External pushbuttons deviation:** Lab PDF §2/§3.1 lists 5 external push
  buttons; this submission uses the on-board keys instead (LEFT=B1,
  DOWN=B2, UP=B3, RIGHT=USER). External RGB LEDs and the potentiometer were
  wired and verified; the external speaker is omitted.
- Remaining bench checks not yet individually recorded: full external RGB
  LED state sequence (red paused indication confirmed), 5-second timeout
  visual countdown/revert, and audible melody on a PB6 speaker/piezo
  (buzzer fallback confirmed working).
- Potentiometer volume verified on PA1 (percentage tracks rotation; note
  that a passive piezo's loudness is largely independent of PWM duty cycle).
- `docs/wiring.svg` / the README wiring table are the authoritative wiring
  diagram. The earlier generated `RT-Spark STM32 Wiring Guide.png` was
  removed because its PA0/status-LED assignment was wrong.
