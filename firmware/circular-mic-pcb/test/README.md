# test: the speech chain on a PC

`run_chain.c` compiles the board's speech chain (`App/Src/beamformer.c`, `mvdr.c`, `vad.c`, `wiener.c`, unchanged)
with the Mac's or PC's C compiler and runs it on a WAV file. Two stubs stand in for the STM32 headers:
`stubs/arm_math.h` (a plain FFT with CMSIS's `arm_rfft_fast_f32` packing and scaling) and `stubs/main.h`
(cycle counter and memory barrier).

```bash
cd firmware/circular-mic-pcb/test
cc -std=c11 -O2 -Istubs -I../App/Inc run_chain.c ../App/Src/beamformer.c ../App/Src/mvdr.c ../App/Src/vad.c ../App/Src/wiener.c -lm -o run_chain
./run_chain mics_8ch.wav out.wav 10      # look direction 10 deg; out.wav = [beam, beam + Wiener]
```

The input is an 8-channel 16-bit 48 kHz WAV in board mic order: a recorder take's `mics_8ch.wav`, or a simulated
scene. Uses:

- Check a change to the DSP before flashing it.
- Re-run a recorded take with different settings (`array_config.h`) and listen to the difference.
- `study/sim/check_firmware.m` builds this and compares it against the MATLAB simulation (2026-12-07: within
  1 LSB of a MATLAB model of the firmware; same SI-SDR and STOI as the simulated chain to 0.1 dB and 0.01).

The look direction is fixed here; on the board it follows the DOA.

## LED ring

`run_leds.c` runs `App/Src/talker.c` and `led_ring.c` (unchanged) through a scripted conversation (talkers taking
turns across the table, a pause, a talker walking round, two at once, clicks) with a fake DOA that sends 15 % of
its estimates somewhere random, and prints every LED's brightness every 20 ms.
`led_preview.html` plays it back on a drawn ring; load two CSVs to compare two versions side by side.

```bash
cc -std=c11 -O2 -Istubs -I../App/Inc run_leds.c ../App/Src/led_ring.c ../App/Src/talker.c -lm -o run_leds
./run_leds > leds.csv        # as the board runs; then open led_preview.html and load leds.csv
./run_leds every > every.csv # follows every estimate (talker.c's stray rule off), to compare
```

Change the tunables at the top of `led_ring.c` or `talker.c`, or the script in `run_leds.c`, rebuild and compare.
