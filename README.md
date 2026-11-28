# Anti-theft alarm

Main alarm application with Arduino Leonardo and STM32F1 sketch entry points.

## Sketches

- `sketch_aug30a_leonardo/sketch_aug30a_leonardo.ino` — full application.
- `sketch_aug30a_stm32/sketch_aug30a_stm32.ino` — STM32F1 entry point that includes the main application.

## Local alert-number setup

The repository does not contain recipient phone numbers. Copy `anti_theft_config.example.h` to `anti_theft_config.h` in the repository root, then set `ALERT_NUMBER_1` through `ALERT_NUMBER_3` in international format. `anti_theft_config.h` is ignored by Git. If it is absent, the sketch builds with empty recipient entries and sends no SMS or calls.

## Libraries and board

The sketch uses Adafruit GFX Library, Adafruit TFTLCD Library, and TouchScreen. Select the matching Leonardo or STM32F1 board for the sketch you open.
