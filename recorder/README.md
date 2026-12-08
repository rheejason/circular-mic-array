# recorder: live view and recording on the PC

One web page, nothing to install: it runs in **Chrome or Edge** (Web Serial is Chromium-only; Safari and Firefox
don't have it) and talks to the board's USB serial port directly.

1. Plug the board into the computer. It powers up, spins the LED ring once, and starts streaming.
2. From the repo folder, serve the page and open it in Chrome or Edge:

   ```bash
   python3 -m http.server -d recorder 8000
   ```

   then go to `http://localhost:8000`. (Serial and folder access need a secure page; localhost counts. Opening
   `index.html` straight from disk may also work in Chrome, but that is untested.)
3. Click **Connect board** and pick the STM32 port. After the first time, the page reconnects by itself when the
   board is plugged in.
4. Type a take name, click **Record**, then **Stop**. The first time it asks for a folder (e.g. `python/captures`).

Each take is a folder named after the take (a second take with the same name gets `_2`, nothing is overwritten):

| File | What |
|---|---|
| `mic0.wav` | mic 0 alone: what a single mic hears |
| `beam.wav` | MVDR beam (blend), no post-filter |
| `beam_wiener.wav` | beam + Wiener post-filter: the board's output |
| `mics_8ch.wav` | all 8 raw mics, to re-run offline (`firmware/circular-mic-pcb/test/run_chain`) |
| `track.csv` | per ms: look direction, VAD speech flag, DOA valid flag |
| `take.json` | name, date, length, USB gaps, and the levels table |

The three versions are lined up sample for sample (the board's processing delay, 1024 samples, is taken out), so
they can be dropped into Audacity or MATLAB side by side. The page also lists the takes in the folder with players
for the three versions and a levels table: level where the board's VAD said noise only and where it said speech.
The drop in the noise-only column is the noise removed. The speech column drops too, by the noise and room echo
under the speech (the beam passes only the talker's direct sound unchanged).

**Listen live** plays one version through the computer. Use headphones: speakers near the board feed back into it.

If the page reports late packets, the board's main loop missed a deadline and those milliseconds of beam and
beam + Wiener are stale (`g_beam_late`; `take.json` counts them per take).

USB gaps are milliseconds that never arrived; a take fills them with silence and `take.json` counts them. Chrome
runs a page less often while it is in the background, so keep the recorder in front while recording (its own
window is fine). If gaps come even then, set `STREAM_MICS 1` in `array_config.h` to send only mic 0 (the beam is
still computed from all 8).

`python/tools/stream_rx.py` does the same from the terminal (`record -s 30 -o name`), for scripted captures, and
doesn't care what is in front. Run it with the repo's Python: `.venv/bin/python python/tools/stream_rx.py ...`
