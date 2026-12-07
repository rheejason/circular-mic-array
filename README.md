# Circular Beamforming Microphone Array

UIUC ECE 395: an 8-mic circular beamforming microphone array (steerable conference-table mic
and acoustic imager).

| Folder | What | Tooling |
|---|---|---|
| `firmware/nucleo-proto/` | Bench prototype: NUCLEO-H753ZI + 4 Adafruit PDM mics on a 3D-printed 45 mm ring | STM32CubeIDE |
| `firmware/circular-mic-pcb/` | Firmware for the custom 8-mic STM32H743 board | STM32CubeIDE |
| `firmware/archive/` | Retired code (board bring-up test) | |
| `hardware/kicad/` | 8-mic board: 8 × T5838 PDM mics → ADAU7118 → STM32H743 SAI | KiCad |
| `hardware/mechanical/` | Bench rig mount and enclosure (STEP / 3MF exports) | Fusion 360 |
| `hardware/bom/` | Bills of materials | |
| `hardware/datasheets/` | Key part datasheets | |
| `recorder/` | PC side: live view, listening and named takes (raw / beam / beam + Wiener) over USB | Web page (Chrome, Edge) |
| `python/tools/` | PC side from the terminal: USB stream receiver and recorder, rig beam check | Python |