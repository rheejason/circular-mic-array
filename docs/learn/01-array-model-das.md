# Lesson 1: array model, steering vectors, delay-and-sum, and where DAS fails

Numbers marked *(computed)* came from `arraydsp/geometry.py` on 2026-11-26: far field, no room, c = 343 m/s.
*(measured)* = rig recordings via `python/tools/beam_check.py`.

## 1. Intuition first

A talker at angle θ sends a sound wave across the table. Each mic hears it at a slightly different time: mics
closer to the talker hear it first. **Delay-and-sum (DAS)** delays each mic so that all copies of the talker
line up, then averages them. The talker adds up perfectly. Sound from other directions lines up differently,
so after the same delays it is out of step and partly cancels.

How much it cancels depends on how different the arrival times are compared to one period of the sound. That
one sentence explains both failures in this lesson:

- **Low frequencies:** the period is long, so the arrival-time differences are a tiny fraction of it. Every
  direction looks "already aligned", and nothing cancels.
- **High frequencies (aliasing):** the period is so short that a delay difference can wrap by a whole period.
  A wrong direction then looks aligned too.

## 2. The model, with every index named

| Symbol | Meaning | In code |
|---|---|---|
| m = 0..N−1 | mic index; N = 8 on the board, 4 on the rig | `m`, `NUM_MICS` |
| **p**_m | mic position; mic m at angle 2πm/N, radius r | `px[m], py[m]` |
| θ | talker azimuth, CCW from +x | `az_deg` |
| **u**(θ) = (cos θ, sin θ) | unit vector toward the talker | `ux, uy` |
| τ_m(θ) = **u**·**p**_m / c | how much **earlier** mic m hears it than the array centre | `tau` |
| k = 0..256 | FFT bin; f_k = k · 48000 / 512 = 93.75 Hz × k | `k`, `f` |

A plane wave S(f) arrives at mic m with a time lead τ_m. A time lead is a phase factor in the FFT, so

$$X_m(f) = S(f)\, d_m(f,\theta), \qquad d_m(f,\theta) = e^{+j2\pi f\tau_m(\theta)}$$

**d**(f,θ) = [d_0 … d_{N−1}] is the **steering vector**: the phase pattern direction θ leaves on the array at
frequency f.

Board example, talker at 0°, *(computed)*:

| mic m | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| τ_m (µs) | +160.3 | +113.4 | 0 | −113.4 | −160.3 | −113.4 | 0 | +113.4 |
| τ_m (samples) | +7.70 | +5.44 | 0 | −5.44 | −7.70 | −5.44 | 0 | +5.44 |
| phase of d_m at 1 kHz | +57.7° | +40.8° | 0° | −40.8° | −57.7° | −40.8° | 0° | +40.8° |

Mic 0 points at the talker, so it hears it 160 µs early; mic 4 is on the far side, 160 µs late.

## 3. DAS

$$\mathbf w(f) = \frac{\mathbf d(f,\theta_{\rm look})}{N}, \qquad Y(f) = \mathbf w^H\mathbf X = \sum_m w_m^*\,X_m$$

w_m* = e^{−j2πfτ_m}/N multiplies away mic m's phase lead (a delay by τ_m), then the sum averages.

**Distortionless:** for the look direction, **w**ᴴ**d** = (1/N) Σ_m e^{−jφ_m}e^{+jφ_m} = 1 at every f. The
talker comes out unchanged (0 dB, no phase shift) at every frequency. MVDR (lesson 3) keeps exactly this
constraint and changes only how the rest of the field is treated.

**Beam pattern:** a unit plane wave from θ gives **X** = **d**(f,θ), so the output is
B(f,θ) = |**w**ᴴ(f) **d**(f,θ)|.

### Map to `steer()` and `process_hop()` in `firmware/nucleo-proto/App/Src/beamformer.c`

```c
float tau = (ux * px[m] + uy * py[m]) / SPEED_OF_SOUND;   // τ_m(θ_look)
float phase = -2.0f * PI * f * tau;                        // −2π f_k τ_m
w[2U*k]      = cosf(phase) / (float)NUM_MICS;              // Re{ w_m*(f_k) }
w[2U*k + 1U] = sinf(phase) / (float)NUM_MICS;              // Im{ w_m*(f_k) }
```

- `weights[m][2k], weights[m][2k+1]` hold **w_m\***, the conjugate, because `process_hop` computes
  `Y += weights[m] · X_m` directly (`arm_cmplx_mult_cmplx_f32` + `arm_add_f32`), which is Σ_m w_m* X_m = **w**ᴴ**X**.
- So any new beamformer (superdirective, MVDR) drops in by writing **conj(w)** into the same table. Only
  `steer()` changes.
- Slot k = 0 is packed: `[0]` = DC, `[1]` = Nyquist (both real). The code gives both a weight of 1/N with no
  phase. Harmless for speech.

## 4. Why DAS fails below ~1 kHz on our aperture

The biggest arrival-time difference on the board is across the diameter: 2r/c = 320.7 µs. As a phase, that is
360° · f · 2r / c:

| f | wavelength | phase spread across 110 mm |
|---|---|---|
| 250 Hz | 137 cm | 29° |
| 500 Hz | 69 cm | 58° |
| 1 kHz | 34 cm | 115° |

At 250 Hz every steering vector is within ±15° of "all ones", whatever the direction. So **w**ᴴ**d**(θ) ≈ 1
for **every** θ and the beam is omnidirectional. Nothing wrong appears; the beam is just too wide. The usual
landmark is ka = 1 (k = 2πf/c, a = r), at f = c/(2πr) = **993 Hz** on the board, 1213 Hz on the rig.

Board DAS steered to 0°, response to a source at 180° *(computed)*:

| f | 120 Hz | 250 Hz | 300 Hz | 500 Hz | 1 kHz | 2 kHz | 4 kHz |
|---|---|---|---|---|---|---|---|
| B(f, 180°) | −0.1 dB | −0.6 dB | −0.8 dB | −2.4 dB | −13.3 dB | −8.3 dB | −4.2 dB |
| −3 dB beamwidth | omni | omni | omni | omni | 135° | 65° | 33° |

Board DAS directivity index (rejection of sound from all directions, lesson 2) *(computed)*:
0.2 / 0.9 / 3.3 / 5.7 / 6.5 / 8.3 / 8.9 dB at 250 / 500 / 1k / 1.5k / 2k / 3k / 4k Hz.

### Measured vs theory (the slide 1 numbers)

The −0.5 / −3.0 / −6.5 dB you quoted are from the **4-mic rig** (45 mm), not the board. Phone noise at 0°, beam
at 0° vs 180°, band levels:

| Band (Hz) | 250–500 | 500–1k | 1k–1.5k | 1.5k–2.5k | 2.5k–4k |
|---|---|---|---|---|---|
| Rig, measured | −0.5 | −3.0 | −6.5 | −14.6 | −3.2 |
| Rig, free-field theory *(computed)* | −0.9 | −3.5 | −10.7 | −21.4 | −2.2 |
| Board, free-field theory *(computed)* | −1.3 | −5.6 | −16.5 | −9.6 | −7.0 |

(Theory = |B|² averaged over the band with a flat spectrum.) The two low bands match theory within ~0.5 dB: the
low-frequency failure is physics, not a firmware bug. The mid bands are shallower than theory; the likely reason is
room reflections reaching the mics from other directions, plus the phone being close and not flat. *That reason is a
guess, not checked.* The board's predicted low end is a bit better but still weak (−1.3 / −5.6 dB), so the board
has the same problem. For the slides: say "rig, measured" for these numbers.

**Why you can't just turn up the cancellation:** at 250 Hz the mics carry almost identical signals. Rejecting
anything means taking large *differences* of nearly equal numbers, which needs big weights of opposite sign. Big
weights also amplify each mic's own independent noise. That trade (directivity vs white noise gain) is lesson 2,
and μ is the knob.

## 5. Spatial aliasing

The mics sample the field in space. Like Nyquist in time, neighbours must be closer than half a wavelength. If
not, the phase between neighbours passes 180° and wraps, and a different direction can produce the same phase
pattern. That copy of the main beam is a **grating lobe**.

$$f_{\rm alias} = \frac{c}{2d}, \qquad d = 2r\sin(\pi/N)$$

| | Board (8 mics, 55 mm) | Rig (4 mics, 45 mm) |
|---|---|---|
| Neighbour spacing d | 42.1 mm | 63.6 mm |
| f_alias (formula) | 4074 Hz | 2695 Hz |
| Grating lobes above −3 dB from | ~4.8 kHz (notebook 01) | ~2.6 kHz |

On a circle the onset is gradual: at 5 kHz the board's worst sidelobe is −1.9 dB *(computed)*, versus the normal
DAS sidelobe of about −8 dB.

For 551: **no weights fix aliasing**, MVDR included. If two directions give (nearly) the same steering vector, any
**w** treats them the same. The board's speech band (300–4000 Hz) stays below aliasing, so the talk's
comparisons should focus there. The Wiener post-filter does not care about direction, so it still helps above it.

## 6. Summary

- Steering vector = per-mic phase lead e^{+j2πfτ_m}; DAS weights = **d**/N; the C table stores **w**\*.
- DAS is distortionless and has the best possible white noise gain (lesson 2), but almost no directivity below
  ~1 kHz because the aperture is small compared to the wavelength.
- Aliasing caps the top (~4.1 kHz formula, ~4.8 kHz in practice on the board).
- Slide 2 material: the table in §2, the 250/500/1k phase-spread table, and a beam-pattern heatmap.

## Check questions

1. In `steer()`, with the talker at 0°: is `tau` for mic 0 positive or negative? Does its weight delay or
   advance mic 0, and by how many samples?
2. Why does the code store d\*/N in `weights` rather than d/N?
3. Would 16 mics on the same 55 mm circle make DAS directional at 300 Hz? What would they change?
4. A fan behind the board (180°) has a 120 Hz hum and broadband noise around 2 kHz. With DAS steered to 0°,
   roughly how much is each reduced?
5. The board has the bigger radius, yet its grating lobes start higher than the rig's. Why?

<details>
<summary>Answers</summary>

1. Positive: τ_0 = +160.3 µs (+7.70 samples). Mic 0 hears the talker first, so the weight e^{−j2πfτ_0}
   **delays** it by 7.7 samples to line it up with the centre.
2. `process_hop` computes Σ weights_m · X_m with no conjugate, and the beamformer output is **w**ᴴ**X** = Σ w_m* X_m.
   So the table must already hold w_m* = d_m*/N.
3. No. The low-frequency limit is set by the aperture (radius) compared to the wavelength, not the mic count.
   More mics push aliasing higher (smaller spacing) and improve white noise gain (10 log₁₀ N), but the 300 Hz
   beam stays omnidirectional. (Superdirective weights are what help at 300 Hz; lesson 2.)
4. 120 Hz: about −0.1 dB, so not at all. 2 kHz: about −8.3 dB *(computed, free field)*.
5. Aliasing depends on the **neighbour spacing**, not the radius: 42.1 mm on the board (8 mics) vs 63.6 mm on the
   rig (4 mics).

</details>
