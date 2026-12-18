# Evidence

Hardware and verification evidence for BCA 182 Laboratory Activity 2.

## Layout

- `hardware/` — demo video and photos from the RT-Spark bench
  - `hardware/BCA182_Lab2_Demo_2026-12-18.mp4` — bench demo, 720×512 cropped
    from 1024×576, 49.6 s (board, breadboard with piezo/LEDs visible, controls,
    LED states; piezo shown on breadboard but not demonstrated as working)
- (optional) `logs/` — UART captures (`[IN]`, `[BTN]`, `[VOL]`, `[APP]`)

## Naming

- Video: `BCA182_Lab2_Demo_YYYY-MM-DD.mp4`
- Photo: `BCA182_Lab2_<subject>_YYYY-MM-DD.jpg`

## Demo video scope (honest coverage)

The video should show what is actually verified on the board:

- Boot splash and LCD playlist
- LEFT select, LEFT confirm, 5 s timeout revert
- On-board DOWN/UP song navigation and LEFT confirm
- RIGHT play/pause (blue/red external LEDs)
- Green LED during selection
- Potentiometer changing LCD volume %
- On-board UART log at 115200 baud
- Onboard buzzer note ticks during playback

Not demonstrated (documented deviations in `../docs/laboratory-report.md`):
external passive piezo/speaker melody, ES8388 3.5 mm jack, external
pushbuttons, official 5 s timeout visual revert capture.

## Size note

Keep video under 100 MB so GitHub accepts it (or use Git LFS for larger files).
