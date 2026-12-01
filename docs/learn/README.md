# ECE 551 learning notes

ECE 551 final talk (Tue Dec 8): speech enhancement on the 8-mic board, MVDR beamforming + a Wiener
post-filter. One file per lesson; each ends with check questions and hidden answers.

| # | Lesson | File | Status |
|---|---|---|---|
| 1 | Array model, steering vectors, DAS, low-frequency failure, spatial aliasing | [01-array-model-das.md](01-array-model-das.md) | written 2026-11-26 |
| 2 | Diffuse noise, coherence matrix Γ, DI and WNG, what μ trades | | |
| 3 | MVDR: superdirective vs data MVDR | | |
| 4 | Wiener post-filter: noise PSD, gain rule, musical noise, decision-directed | | |
| 5 | VAD basics and why noise estimates need it | | |

## Starting point (checked 2026-11-26)

**Already exists**

- `../circular-mic-array(old)/python/arraydsp/geometry.py`: `BOARD_8MIC` (8 mics, 55 mm), `farfield_steering`,
  `diffuse_coherence` (Γ), `beam_pattern` (DAS only). No DI or WNG function: DI was computed in notebook 01,
  WNG has never been computed in code.
- `.../arraydsp/sim.py`: one source in a shoebox room + white noise at the mics. No diffuse ambience, no second
  (fan) source.
- `firmware/nucleo-proto/App/Src/beamformer.c`: DAS in C. STFT 512, hop 256, sqrt-Hann, overlap-add, one complex
  weight per mic per bin from `steer()`. A new beamformer only needs a new weight table.
- `doa.c`: GCC-PHAT + SRP-PHAT; an energy gate, not a VAD.
- `python/captures/`: 4-mic rig recordings (10–15 s, 4 mics + the firmware's DAS beam as a 5th channel).
  `python/tools/beam_check.py` gives the measured DAS rejection per band.
- `firmware/circular-mic-pcb/`: board bring-up with SAI TDM-8 capture and an LED level meter. No USB stream yet.

**Has to be built for 551** (Python): an MVDR function (shared by DAS / superdirective / data MVDR), DI/WNG plots,
an STFT pipeline with the post-filter, a room sim with diffuse noise + a fan, metrics (band SNR, PESQ, STOI), and
real-data runs on the rig captures.
