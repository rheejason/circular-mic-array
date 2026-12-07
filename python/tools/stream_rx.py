"""Receive the 8-mic board's USB stream (STM32 Virtual COM port) from the command line.

The browser app recorder/index.html does the same with a UI. Both read the packets of firmware stream.c:
"BEAM", seq, look direction, VAD/DOA flags, then per sample the raw mics, the beam and the beam + Wiener output.

    python python/tools/stream_rx.py rate                      # byte rate for 5 s
    python python/tools/stream_rx.py check -s 10               # framing, seq gaps and levels for 10 s
    python python/tools/stream_rx.py tap                       # tap a mic: prints which channel spiked
    python python/tools/stream_rx.py record -s 30 -o fan_demo  # take folder python/captures/fan_demo/

A take folder holds mic0.wav (unprocessed), beam.wav, beam_wiener.wav (the board's output), mics_8ch.wav
(all raw mics, for re-running the chain offline) and track.csv (look direction and VAD per ms). The processed
files are shifted back by OUT_DELAY, so all files line up sample for sample.
"""
import argparse
import csv
import struct
import sys
import time
import wave
from datetime import datetime
from pathlib import Path

import numpy as np
import serial
from serial.tools import list_ports

# Must match the firmware (array_config.h, stream.c)
FS = 48000
BLOCK = 48                                  # samples per packet (1 ms)
OUT_DELAY = 1024                            # beam and out lag the mics by this many samples (OUT_DELAY)
MAGIC = b"BEAM"
HEADER = struct.Struct("<4sIHBB")           # magic, seq, look direction x10, flags, channels per sample

WARMUP_PACKETS = 50     # skip blocks that sat in the board's ring while the port was closed
NO_DATA_TIMEOUT = 2.0   # seconds without any bytes before giving up
CAPTURES = Path(__file__).resolve().parents[1] / "captures"


def find_port():
    for p in list_ports.comports():
        if p.vid == 0x0483 and p.pid == 0x5740:
            return p.device
    sys.exit("Board not found. Is the USB-C cable plugged in and the LED ring spun once at power-up?")


def read_some(ser, last_data):
    data = ser.read(ser.in_waiting or 1)
    if data:
        return data, time.monotonic()
    if time.monotonic() - last_data > NO_DATA_TIMEOUT:
        sys.exit("No data from the board. Is the streaming firmware flashed and running?")
    return data, last_data


def packets(ser, stats):
    """Yield (seq, look_az_deg, flags, pcm[48, n_ch]) per packet. Resyncs on MAGIC if out of step."""
    buf = bytearray()
    last_data = time.monotonic()
    while True:
        data, last_data = read_some(ser, last_data)
        buf += data
        while True:
            i = buf.find(MAGIC)
            if i < 0 or len(buf) - i < HEADER.size:
                stats["skipped_bytes"] += max(i, 0) if i >= 0 else max(len(buf) - 3, 0)
                del buf[:i if i >= 0 else -3]           # keep a possible partial MAGIC
                break
            _, seq, az_x10, flags, n_ch = HEADER.unpack_from(buf, i)
            if not 3 <= n_ch <= 10:                     # "BEAM" inside the audio, not a header
                stats["skipped_bytes"] += i + 1
                del buf[:i + 1]
                continue
            size = HEADER.size + BLOCK * n_ch * 2
            if len(buf) - i < size:
                break
            stats["skipped_bytes"] += i
            pcm = np.frombuffer(bytes(buf[i + HEADER.size:i + size]), dtype="<i2").reshape(BLOCK, n_ch)
            del buf[:i + size]
            yield seq, az_x10 / 10.0, flags, pcm


def receive(ser, seconds):
    """Collect `seconds` of audio + the per-ms track. Lost packets become zeros so timing stays correct."""
    want = int(round(seconds * 1000))
    stats = {"skipped_bytes": 0, "gaps": 0, "missing": 0, "late": 0}
    blocks, track = [], []
    last = None
    for k, (seq, az, flags, pcm) in enumerate(packets(ser, stats)):
        if k == WARMUP_PACKETS:
            stats["skipped_bytes"] = 0              # a partial packet at port open is expected
        if k >= WARMUP_PACKETS:
            lost = min((seq - last - 1) & 0xFFFFFFFF, want - len(blocks))
            if lost:
                stats["gaps"] += 1
                stats["missing"] += lost
                blocks += [np.zeros_like(pcm)] * lost
                track += [(np.nan, 0, 0)] * lost
            blocks.append(pcm)
            track.append((az, flags & 1, (flags >> 1) & 1))
            stats["late"] += bool(flags & 4)
            if len(blocks) >= want:
                break
        last = seq
    return np.concatenate(blocks[:want]), np.array(track[:want]), stats


def print_stats(stats):
    print(f"seq gaps: {stats['gaps']} ({stats['missing']} blocks missing)   resync bytes: {stats['skipped_bytes']}")
    if stats["late"]:
        print(f"warning: {stats['late']} packets had stale beam/out audio (the board's main loop fell behind)")


def channel_names(n_ch):
    return [f"mic {m}" for m in range(n_ch - 2)] + ["beam", "beam+wiener"]


def print_levels(audio):
    for c, name in enumerate(channel_names(audio.shape[1])):
        ch = audio[:, c].astype(float)
        print(f"  {name:12s} rms {ch.std():8.1f}   peak {np.abs(ch).max():6.0f}")


def write_wav(path, samples):
    samples = np.ascontiguousarray(samples, dtype="<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(samples.shape[1] if samples.ndim == 2 else 1)
        w.setsampwidth(2)
        w.setframerate(FS)
        w.writeframes(samples.tobytes())


def compare(mic0, beam, out, speech):
    """Level of each version where the board's VAD said noise only, and where it said speech (dBFS)."""
    def db(x, sel):
        return 10 * np.log10(np.mean((x[sel].astype(float) / 32768) ** 2) + 1e-12) if sel.any() else np.nan
    rows = []
    for name, x in (("mic 0 (raw)", mic0), ("beam", beam), ("beam + wiener", out)):
        rows.append((name, db(x, ~speech), db(x, speech)))
    print("                 noise-only   speech     (dBFS, split by the board's VAD)")
    for name, n, s in rows:
        print(f"  {name:14s} {n:8.1f}   {s:8.1f}    noise {n - rows[0][1]:+5.1f} dB vs mic 0")


def save_take(name, audio, track):
    """Line the processed channels up with the mics and write the take folder."""
    n_mics = audio.shape[1] - 2
    n = len(audio) - OUT_DELAY
    mics, proc = audio[:n, :n_mics], audio[OUT_DELAY:, n_mics:]
    track = track[: n // BLOCK]
    speech = np.repeat(track[:, 1] > 0, BLOCK)[:n]
    speech = np.pad(speech, (0, n - len(speech)))

    folder = CAPTURES / name
    folder.mkdir(parents=True, exist_ok=False)
    write_wav(folder / "mic0.wav", mics[:, 0])
    write_wav(folder / "beam.wav", proc[:, 0])
    write_wav(folder / "beam_wiener.wav", proc[:, 1])
    write_wav(folder / f"mics_{n_mics}ch.wav", mics)
    with open(folder / "track.csv", "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["time_s", "look_az_deg", "speech", "doa_valid"])
        for k, (az, sp, valid) in enumerate(track):
            w.writerow([f"{k / 1000:.3f}", f"{az:.1f}", int(sp), int(valid)])
    compare(mics[:, 0], proc[:, 0], proc[:, 1], speech)
    print(f"saved {folder}")


def cmd_rate(ser, seconds):
    time.sleep(0.2)
    ser.reset_input_buffer()
    n = 0
    t0 = time.monotonic()
    last_data = t0
    while (t := time.monotonic() - t0) < seconds:
        data, last_data = read_some(ser, last_data)
        n += len(data)
    print(f"{n:,} bytes in {t:.2f} s = {n / t:,.0f} bytes/s (972,000 expected with all 8 mics)")


def cmd_check(ser, seconds):
    audio, _, stats = receive(ser, seconds)
    print_stats(stats)
    print_levels(audio)
    print("PASS" if stats["gaps"] == 0 and stats["skipped_bytes"] == 0 else "FAIL")


def cmd_record(ser, seconds, name):
    name = name or datetime.now().strftime("take_%Y%m%d_%H%M%S")
    print(f"recording {seconds} s ...")
    audio, track, stats = receive(ser, seconds + OUT_DELAY / FS)
    print_stats(stats)
    save_take(name, audio, track)


def cmd_tap(ser, seconds):
    """Every 0.25 s: if one mic is much louder than the rest (a tap or scratch on it), print which channel."""
    stats = {"skipped_bytes": 0}
    window = []
    print(f"tap each mic in turn (Ctrl-C to stop, or after {seconds:.0f} s). Channel m must be mic m on the ring.")
    t_end = time.monotonic() + seconds
    for k, (_, _, _, pcm) in enumerate(packets(ser, stats)):
        if k < WARMUP_PACKETS:
            continue
        window.append(pcm[:, :-2])
        if len(window) < 250:
            continue
        peaks = np.abs(np.concatenate(window).astype(float)).max(axis=0)
        window = []
        order = np.argsort(peaks)[::-1]
        loudest, second = peaks[order[0]], max(peaks[order[1]], 1.0)
        if loudest > 2000 and loudest / second > 2.0:
            bar = " ".join(f"{int(p):6d}" for p in peaks)
            print(f"  channel {order[0]}  ({loudest / second:4.1f}x the next)   peaks: {bar}")
        if time.monotonic() > t_end:
            break


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("test", choices=["rate", "check", "record", "tap"])
    p.add_argument("-s", "--seconds", type=float, default=5.0)
    p.add_argument("-o", "--out", help="take name for record (default: take_<time>)")
    p.add_argument("-p", "--port", help="serial port (default: find the board automatically)")
    args = p.parse_args()

    with serial.Serial(args.port or find_port(), timeout=0.1) as ser:     # baud rate is ignored for USB CDC
        ser.reset_input_buffer()
        if args.test == "rate":
            cmd_rate(ser, args.seconds)
        elif args.test == "check":
            cmd_check(ser, args.seconds)
        elif args.test == "tap":
            cmd_tap(ser, max(args.seconds, 60.0))
        else:
            cmd_record(ser, args.seconds, args.out)


if __name__ == "__main__":
    main()
