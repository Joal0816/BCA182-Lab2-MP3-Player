# Laboratory Activity 2: Personal MP3 Player

Full report: [docs/BCA182_Lab2_Report.pdf](docs/BCA182_Lab2_Report.pdf).

## Course Information
- **Course:** BCA 182 – Embedded Systems Programming
- **Institution:** Mindanao State University – Iligan Institute of Technology (MSU-IIT)
- **Target Microcontroller:** STM32F407ZGT6 (RT-Thread RT-Spark Board / ARM Cortex-M4 @ 168 MHz)
- **RTOS:** FreeRTOS (Native preemptive/cooperative multitasking)
- **Framework:** STM32Cube HAL via PlatformIO

---

## 1. Overview & Architecture

This project implements a multi-threaded embedded MP3/audio player adhering strictly to all requirements in **Laboratory Activity 2: Personal MP3 Player**:

- **Song Selection:** 8 distinct musical pieces playable via binary push buttons and playlist taps.
- **Binary Input:** Buttons 2, 3, and 4 represent a 3-bit binary number ($2^2, 2^1, 2^0$) indexing songs 0 through 7. Hold a B2-B4 combination and press B1 (lab procedure), or tap DOWN for next and UP for previous to move the playlist cursor.
- **Selection & Confirmation:** Button 1 selects the highlighted song. A 5-second countdown window is displayed; pressing Button 1 again confirms the choice. If left untouched for 5 seconds, the countdown times out and the player reverts to normal operation.
- **Playback Control:** `USER` (external button on PA0 / P2 pin 12 to GND, or the on-board RIGHT key PC4) toggles Play/Pause/Stop. On-board LEFT/DOWN/UP substitute B1/B2/B3; external B4 stays on PG3 (P2 pin 21).
- **RGB LED Feedback:**
  - **Blue LED:** Song is actively playing.
  - **Red LED:** Player is paused.
  - **Green LED:** Changing/selecting a song (5-second confirmation window active).
- **LCD Display (Protected via Mutex):**
  - Modern dark playlist UI: header with state chip, all 8 tracks with live cursor/selection highlighting, animated equalizer bars on the active track while playing, bottom mini-player with title, composer, volume bar/percentage.
  - Confirmation screen: green candidate row, `Ns  B1:OK  USER:Cancel` prompt, and a 5-second countdown bar.
- **Volume Control:** 12-bit ADC reads an external potentiometer (pin `A0` / `PA1`) to dynamically modulate output volume (0% to 100%).
- **LED Matrix (extra):** Onboard 19-LED SK6805 matrix (PF2 enable, PA7 data) shows a per-song color: dim when stopped, full color when playing, red when paused, candidate color while confirming, live color during binary preview.
- **Onboard Buzzer Fallback:** PB0 active buzzer ticks on each note onset (duration 1–25 ms scaled by volume) so playback is audible without an external speaker; full melody is on PB6 PWM.
- **UART Interface:** Transmits interactive operating instructions and status updates over USART1 (115200 baud).
- **Concurrency & RTOS:** Implemented using 3 dedicated FreeRTOS threads:
  1. `update_lcd_leds_thread`: Manages display updates under mutex lock and drives RGB LEDs.
  2. `polling_buttons`: Debounces push buttons, handles 3-bit binary selection, Button 1 confirmation, and playback toggles.
  3. `adjust_volume`: Samples potentiometer ADC and adjusts sound volume.
  - Uses FreeRTOS Software Timers to implement the required `Ticker` (recurring 1 ms music note sequencer) and `Timeout` (one-shot 5s selection confirmation) interfaces, per the lab's Timeout-vs-Ticker requirement.

---

## 2. Hardware Pin Mapping

| Peripheral | Board Pin / Net | MCU Pin | Configuration / Notes |
| :--- | :--- | :--- | :--- |
| **Button 1 (Select/Confirm)** | P2 pin 16 or on-board LEFT | `PG0` or `PC0` | Active-LOW, internal pull-up; button to GND |
| **Button 2 (Bit 2 - MSB)** | P2 pin 19 or on-board DOWN | `PG1` or `PC1` | Active-LOW, internal pull-up; button to GND |
| **Button 3 (Bit 1)** | P2 pin 22 or on-board UP | `PG2` or `PC5` | Active-LOW, internal pull-up; button to GND |
| **Button 4 (Bit 0 - LSB)** | P2 pin 21 | `PG3` | Active-LOW, internal pull-up; button to GND (external only) |
| **User Button (Play/Pause)** | P2 pin 12 | `PA0` | Active-LOW; button to GND (internal pull-up). |
| **Potentiometer (Volume)** | P2 pin 11 | `PA1` | ADC1 Channel 1; wiper to PA1, ends to 3.3 V/GND |
| **Red LED** | P2 pin 23 | `PG5` | Active-HIGH; 330 $\Omega$ to GND |
| **Green LED** | P2 pin 26 | `PG6` | Active-HIGH; 330 $\Omega$ to GND |
| **Blue LED** | P2 pin 28 | `PG7` | Active-HIGH; 330 $\Omega$ to GND |
| **Audio Output** | P2 pin 5 | `PB6` | TIM4 Channel 1 PWM; 100 $\Omega$ + speaker to GND. Does not use the ES8388 jack. |
| **LCD Parallel Port** | FSMC 8080 Bus | `PD/PE/PF/PG` | 240x240 ST7789 IPS LCD display |
| **UART TX / RX** | USART1 | `PA9` / `PA10` | 115200 baud, 8-N-1 |

> **Board notes:** P2 is the 20x2 header on the right edge of the RT-Spark. GND pins include 6, 14, 20, 25, and 39; 3.3 V is on pins 1 and 17. The on-board keys are `LEFT=PC0` (B1), `DOWN=PC1` (B2), `UP=PC5` (B3), `RIGHT=PC4` (USER play/pause). The on-board RGB LED is active-LOW and is not used; the lab uses external active-HIGH LEDs on PG5/PG6/PG7. Button 1 no longer uses PB0; the onboard active buzzer on PB0 ticks note onsets as an audible fallback.

### 2.1 Required Lab Hardware

The Lab Activity 2 PDF §2/§3.1 hardware list requires external parts: breadboard, 4 × 330 $\Omega$ resistors, 4 external push buttons, 1 × 100 $\Omega$ resistor, 1 × 10 k$\Omega$ potentiometer, 1 × ABI-001-RC speaker, 3 external LEDs (RGB), and 5 external push buttons total. The board supplies the STM32, LCD, and UART; on-board keys are a **bench substitute only**, not a replacement for the graded wiring.

| Part | Qty | Connection / notes |
| :--- | :-- | :--- |
| External pushbuttons B1–B4 | 4 | Lab requirement: P2 pins 16/19/22/21 (PG0–PG3) to GND; on-board LEFT/DOWN/UP substitute B1–B3 for bench testing; B4 is external only |
| External USER pushbutton | 1 | Lab requirement: `PA0` (P2 pin 12) to GND; on-board RIGHT is a bench substitute only (external pushbuttons omitted in this submission) |
| Red, green, blue LEDs | 3 | Lab requirement: `PG5` (pin 23), `PG6` (26), `PG7` (28); each through 330 $\Omega$ to GND |
| 10 k$\Omega$ potentiometer | 1 | Lab requirement: wiper to `PA1` (pin 11); ends to 3.3 V and GND (wired and verified) |
| Speaker (ABI-001-RC) | 1 | Lab requirement: via 3.5 mm ES8388 jack. Current firmware instead drives `PB6` (pin 5) → 100 $\Omega$ → piezo/speaker → GND (documented deviation); onboard PB0 buzzer only ticks note onsets |
| Breadboard + jumpers | 1 set | Use 3.3 V (pins 1/17) and GND (6/14/20/25/39) |

The on-board ES8388 codec and 3.5 mm jack are **not** used by this firmware; audio is the `PB6` PWM tone output. If the speaker is a dynamic 8 $\Omega$ type, drive it through an NPN transistor (1 k$\Omega$ base resistor) instead of loading the GPIO; a piezo is fine with the 100 $\Omega$ resistor.

---

## 3. Song Library

All 8 songs defined in `song_def.h` are implemented:
1. `[000]` **Fur Elise** — *Beethoven*
2. `[001]` **Canon In D** — *Pachelbel*
3. `[010]` **Minuet in G major** — *Bach*
4. `[011]` **Turkish March** — *Mozart*
5. `[100]` **Nocturne in E-flat** — *Chopin*
6. `[101]` **Waltz No. 2** — *Shostakovich*
7. `[110]` **Nocturne in C-sharp** — *Chopin*
8. `[111]` **Symphony No. 40** — *Mozart*

---

## 4. Building and Verification

### Firmware Build
```bash
pio run -e black_f407zg
```
- **Target:** STM32F407ZGT6
- **Result:** Successfully compiles with 0 errors and 0 warnings.
- **Footprint:** 39,908 B Flash (3.8%), 41,944 B RAM (32.0%).

### Native Unit Tests
```bash
pio test -e native
```
- **Test Suites:**
  1. `test_song_selection`: Verifies array counts, valid notes/beats, titles, and boundary behavior.
  2. `test_binary_button_decoder`: Verifies active-low and raw 3-bit binary decoding for all 8 button states.
  3. `test_volume_scaling`: Verifies 12-bit ADC quantization to 0–100% volume and gain scaling.
  4. `test_state_machine`: Verifies all player states (`STOPPED`, `PLAYING`, `PAUSED`, `CONFIRMING`), Button 1 confirmation, countdown decrements, and 5-second timeout auto-reverts.
- **Test Results:** 18/18 test cases passing.
- **Host prerequisite:** `gcc` and `g++` must be on `PATH` (MinGW-w64/MSYS2 on Windows). The target ARM toolchain is not used for native tests.

### Static Code Analysis
```bash
pio check -e black_f407zg --severity high --severity medium
```
- **Result:** cppcheck PASSED — no defects found (high/medium severity).

---

## 5. Hardware Demo Checklist

Run through this once on the RT-Spark board to verify every lab requirement on hardware.
Flash with `pio run -e black_f407zg -t upload`, then open a serial terminal at 115200 baud.

Bench demo video: [evidence/hardware/BCA182_Lab2_Demo_2026-12-18.mp4](evidence/hardware/BCA182_Lab2_Demo_2026-12-18.mp4) (cropped 720×512, 49.6 s; board, breadboard with piezo/LEDs visible, controls, LED states).

**Bench status (2026-12-18/19):** LCD, on-board keys, selection/confirm, play/pause, UART logs, pot volume %, volume-scaled buzzer feedback, 3 external RGB LEDs (PG5/PG6/PG7 via 330 Ω), and PB6 PWM (LED test) are verified on the board. The external passive piezo produced no output in direct tests and is omitted; audio feedback uses the onboard PB0 active buzzer. External pushbuttons are omitted (on-board LEFT/DOWN/UP = B1/B2/B3, RIGHT = USER; external B4 only enables binary bit 0). The ABI-001-RC/ES8388 jack speaker, 5 s timeout visual revert, and external wired buttons remain unverified / documented deviations.

| # | Action | Expected result | Lab requirement |
| :-- | :--- | :--- | :--- |
| 1 | Power on | LCD shows boot screen, UART prints the usage instructions | UART instructions, LCD init |
| 2 | Wait / idle | UART prints `[APP] polling started` and an initial `[VOL] n%` line, then stays quiet; board enters sleep between events | Sleep mode |
| 3 | Leave all buttons released, press Button 1 (on-board LEFT or `PG0`, P2 pin 16) | Candidate = song 1 (binary 000) shown in green confirmation screen | Binary selection (all low = first song) |
| 4 | Hold B2 (on-board DOWN or `PG1`, pin 19) + B3 (on-board UP or `PG2`, pin 22) (binary 110), press Button 1 | Candidate = Symphony No. 40 shown; green LED on; 5 s countdown ticks | Song select + confirmation message + green LED |
| 5 | Press Button 1 again within 5 s | Song starts, blue LED on, LCD shows title + composer | Confirm + playing state |
| 6 | Do nothing for 5 s after selecting (new selection) | Countdown expires, previous playback continues normally | 5-second Timeout |
| 7 | Press USER — on-board RIGHT (PC4) or PA0 (P2 pin 12) to GND | Playback pauses, red LED on, LCD shows PAUSED, UART prints `[BTN] pause` | USER stop/play + red LED |
| 8 | Press USER again | Playback resumes from the current note, blue LED on, UART prints `[BTN] resume` | USER stop/play |
| 9 | Turn the potentiometer on PA1 (P2 pin 11) | Volume % bar on LCD changes, loudness changes | Volume control |
| 10 | Confirm any song and listen to the speaker on PB6 (P2 pin 5) | Notes play at the tempo of the selected song, loop when finished | Ticker-driven music playback |
| 11 | Check UART terminal | Instructions block at boot (115200 8-N-1), plus `[BTN]`, `[VOL]`, and `[APP]` event lines during use | UART instructions |
