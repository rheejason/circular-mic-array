# Board bring-up test (archived)

Used in November 2026 to verify the 8-mic board: all 8 mics on the TDM-8 stream, all 16 ring LEDs, and that the two
mics on each PDM data line are really two different mics. Every check passed, so it was taken out of the build.

What it does: an LED level meter. The two LEDs next to each mic light up by how far that mic is above its own quiet
level, and USART3 (J3, 115200 baud) prints per-mic levels and the per-data-line pair check once a second. The comment
at the top of `board_test.c` explains each number.

## Running it again (e.g. on a second board)

1. Copy `board_test.c` into `firmware/circular-mic-pcb/Core/Src/` and `board_test.h` into `Core/Inc/`.
2. In `main.c`, inside the USER CODE blocks: `#include "board_test.h"` (Includes), `board_test_init();` (block 2),
   `board_test_loop();` (block 3, inside `while (1)`).
3. Make sure nothing else defines `HAL_SAI_RxHalfCpltCallback` / `HAL_SAI_RxCpltCallback`: the app's `mic_capture.c`
   does, so leave it out of the build while the test runs.

It needs the same CubeMX config as the app (SAI1 TDM-8, I2C1, USART3) and `tlc59116.c`, which stays in the project.
