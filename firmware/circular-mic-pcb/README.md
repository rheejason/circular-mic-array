# circular-mic-pcb: 8-mic board firmware

CubeIDE project for the custom board (STM32H753ZI, 8 × T5838 → ADAU7118 → SAI1 TDM-8, 16-LED ring on a TLC59116F).
The CubeMX config was verified with the bring-up test (now in `../archive/board-test/`).

## App code (`App/`)

| File | Job |
|---|---|
| `array_config.h` | 8 mics, 55 mm, `BOARD_FLIPPED`, capture gain, DOA constants |
| `app_main.c` | Called from `main.c`: caches on, starts LEDs, DOA and capture; main loop |
| `mic_capture.c` | SAI DMA halves (1 ms) → slot-to-mic remap → DC blocker → gain → int16 block |
| `stream.c` | "MIC8" packets (776 B per ms) over USB CDC, read by `python/tools/stream_rx.py` |
| `doa.c` | GCC-PHAT + SRP-PHAT, copied unchanged from `nucleo-proto` (only `array_config.h` differs) |
| `led_ring.c` | Talker direction as a soft cos² hill on the ring; tunables at the top of the file |

`Core/Src/tlc59116.c` is the LED chip driver. CMSIS-DSP (`Drivers/CMSIS/DSP`) is linked as in `nucleo-proto`.

## CubeMX: the one change before building

The .ioc enables the USB peripheral but not the USB device stack, so `usbd_cdc_if.h` doesn't exist yet.

1. *Middleware and Software Packs → USB_DEVICE*: **Class For FS IP = Communication Device Class (Virtual Port Com)**.
2. Same panel, *Parameter Settings*: **USBD_SELF_POWERED = Disabled** (the board is powered from USB).
3. *Project Manager → Linker Settings*: **Minimum Stack Size = 0x2000** (same as `nucleo-proto`).
4. Generate code. `MX_USB_OTG_FS_PCD_Init()` becomes `MX_USB_DEVICE_Init()`; `app_init()` / `app_loop()` stay
   in their USER CODE blocks. Check that *Paths and Symbols* still lists `App/Inc`, `Drivers/CMSIS/DSP/Include`,
   `ARM_MATH_CM7`, the `App` source folder and the `arm_cortexM7lfdp_math` library.

Nothing else changes: the clocks (400 MHz core, PLL2 → SAI 49.152 MHz, PLL3 → USB 48 MHz) stay as verified.

## First run: what to check

Live Expressions: `g_cb_count` (+1000/s), `g_sai_err_count` (0), `g_stream_drops` (0), `g_clip_count` (0 in normal
speech), `g_doa_updates` (~10/s), `g_doa_overruns` (0), `g_led_i2c_errors` (0).

```bash
python python/tools/stream_rx.py check -s 10      # framing, gaps and per-mic levels
python python/tools/stream_rx.py tap               # tap mic m: must print channel m
python python/tools/stream_rx.py record -s 10 -o board_first   # WAVs in python/captures/
```

If the tap test shows the channels mirrored around the ring, set `BOARD_FLIPPED 1`. LED test knobs
(no talking needed): `g_led_test_az` = an angle shows a fixed hill, `g_led_spin_dps` = 20 sweeps it round.

## Reference: the original port plan (already applied)

Written before the board existed. The .ioc as built differs in the clocks: 400 MHz core, SAI1 from PLL2,
USB from PLL3 (no HSI48/CRS). Trust the .ioc over this table.


| Setting | nucleo-proto | final board |
|---|---|---|
| HSE | 8 MHz bypass (ST-LINK MCO) | **16 MHz crystal** (HSE "Crystal/Ceramic Resonator" → `RCC_HSE_ON`). Left on BYPASS the crystal never starts, `HAL_RCC_OscConfig` fails and the board hangs in `Error_Handler` |
| PLL1 | M = 1, N = 120, P = 2 → 480 MHz | **M = 2**, N = 120, P = 2 → 480 MHz (same VCO, 8 MHz input) |
| PLL3 → SAI1 | M = 2, N = 49, FRACN = 1245, P = 4 → 49.152 MHz | **M = 4**, N = 49, FRACN = 1245, P = 4 → 49.152 MHz (−0.45 ppm) |
| USB clock | HSI48 + CRS synced to USB SOF | unchanged |
| Supply | LDO, VOS0 | unchanged (H753/H743 LQFP-144 has no SMPS) |
| PA9 VBUS, PA8 SOF | assigned | remove (not connected on the board; `vbus_sensing_enable` is already DISABLE) |
| PDM2PCM, CRC | used | remove |
| SAI1 block A | PDM, 4 mics | **Master receive, free protocol, TDM-8** (below) |
| Pins | PE2 CK1, PE4 D2, PE6 D1 | **PE4 SAI1_FS_A, PE5 SAI1_SCK_A, PE6 SAI1_SD_A**, MCLK off, GPIO speed high |
| LEDs | LD1 PB0, LD3 PB14 | same pins if the board LEDs are added there |
| USART3 (debug) | PD8 TX, PD9 RX (ST-LINK VCP) | **PB10 TX, PB11 RX** on J3 pins 6 / 5; use a 3.3 V USB-serial adapter |
| I2C1 | — | PB6 SCL, PB7 SDA, 400 kHz (TLC59116F at 7-bit 0x60, HAL address 0xC0) |
| DMA for SAI1_A | halfword | **word** (32-bit) on both sides, circular |
| Nucleo-only pins | ETH (PA1/2/7, PB13, PC1/4/5, PG11/13), LSE (PC14/15), PC13 button, PE1 LED, PD10, PG7 | remove; nothing is connected to them on the board |
| SYS → Debug | not set | **Serial Wire**, so PA13/PA14 can never be reassigned |
| USB descriptor | self-powered, 100 mA | `USBD_SELF_POWERED 0`, `USBD_MAX_POWER 0xFA` (500 mA); board is bus-powered |
| D-cache | off | keep off (or clean/invalidate the DMA buffer if you turn it on) |

## TLC59116F start-up

Power-up state: MODE1 SLEEP = 1 (oscillator off) and LEDOUT0–3 = 0 (all LEDs off). To use it:
1. Write MODE1 (00h) = 0x00 to start the oscillator; wait at least 500 µs.
2. Write LEDOUT0–3 (14h–17h) = 0xAA so each LED follows its PWMx register (02h–11h), then set PWMx = 0–255.

LED k (OUTk, register PWM0 + k) sits at 281.25° + 22.5°·k, counter-clockwise from MK3 (0°).

## SAI1 block A for the ADAU7118

The ADAU7118 runs in standalone hardware mode: TDM-8, 32-bit slots, 24-bit data, 64x decimation, data delayed 1 BCLK
after FSYNC, SDATA changes on BCLK falling edge. The STM32 is the clock master.

| HAL field | Value |
|---|---|
| AudioMode | SAI_MODEMASTER_RX |
| Protocol | SAI_FREE_PROTOCOL |
| DataSize | SAI_DATASIZE_32 (24-bit sample in the top 24 bits) |
| FirstBit | SAI_FIRSTBIT_MSB |
| ClockStrobing | SAI_CLOCKSTROBING_RISINGEDGE (sample on rising edge) |
| AudioFrequency | SAI_AUDIO_FREQUENCY_48K (HAL computes MCKDIV = 4 → BCLK 12.288 MHz) |
| MckOutput | disabled |
| FrameLength / ActiveFrameLength | 256 / 1 |
| FSDefinition / FSPolarity / FSOffset | SAI_FS_STARTFRAME / SAI_FS_ACTIVE_HIGH / SAI_FS_BEFOREFIRSTBIT |
| SlotSize / SlotNumber / SlotActive | SAI_SLOTSIZE_32B / 8 / 0xFF |
| DMA | circular, word (32-bit) memory and peripheral size, buffer in AXI SRAM |

Do not raise BCLK above 12.288 MHz: the level shifter round trip leaves about 8 ns of margin.
