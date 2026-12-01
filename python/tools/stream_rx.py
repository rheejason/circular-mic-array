"""Receive the USB audio stream (STM32 Virtual ComPort) from the 4-mic rig or the 8-mic board.

The packet type is detected from its first 4 bytes: "MICB" = rig (4 mics + beam), "MIC8" = board (8 mics).

    python python/tools/stream_rx.py rate              # byte rate for 5 s
    python python/tools/stream_rx.py check -s 10       # packet framing and seq gaps for 10 s
    python python/tools/stream_rx.py record -s 10 -o snap_0deg   # save .npy + .wav to python/captures/
    python python/tools/stream_rx.py tap               # live: tap a mic, it prints which channel spiked
"""
import argparse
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
BLOCK_SAMPLES = 48
FS = 48000
HEADER = struct.Struct("<4sI")                                  # magic, seq
FORMATS = {                                                     # magic -> (mics, has beam channel)
    b"MICB": (4, True),                                         # rig: 4 mics + beam, 488 bytes
    b"MIC8": (8, False),                                        # board: 8 mics, 776 bytes
}

# Set by detect_format() once the first packet is seen
MAGIC = b"MIC8"
NUM_MICS = 8
HAS_BEAM = False
NUM_CH = 8
PACKET_BYTES = HEADER.size + BLOCK_SAMPLES * NUM_CH * 2

WARMUP_PACKETS = 50     # skip blocks that sat in the board's ring while the port was closed
NO_DATA_TIMEOUT = 2.0   # seconds without any bytes before giving up
CAPTURES = Path(__file__).resolve().parents[1] / "captures"


def find_port():
    for p in list_ports.comports():
        if p.vid == 0x0483 and p.pid == 0x5740:
            return p.device
    sys.exit("STM32 Virtual ComPort not found. Is the USB cable plugged in (rig: CN13 user USB; board: USB-C)?")


def open_port(port):
    ser = serial.Serial(port, timeout=0.1)      # baud rate is ignored for USB CDC
    ser.reset_input_buffer()
    return ser


def read_some(ser, last_data):
    data = ser.read(ser.in_waiting or 1)
    if data:
        return data, time.monotonic()
    if time.monotonic() - last_data > NO_DATA_TIMEOUT:
        sys.exit("No data from the board. Is the streaming firmware flashed and running?")
    return data, last_data


def detect_format(ser):
    """Read until a known MAGIC shows up and set the packet layout to match."""
    global MAGIC, NUM_MICS, HAS_BEAM, NUM_CH, PACKET_BYTES
    buf = bytearray()
    last_data = time.monotonic()
    while True:
        data, last_data = read_some(ser, last_data)
        buf += data
        hits = [(buf.find(m), m) for m in FORMATS if buf.find(m) >= 0]
        if hits:
            MAGIC = min(hits)[1]
            NUM_MICS, HAS_BEAM = FORMATS[MAGIC]
            NUM_CH = NUM_MICS + int(HAS_BEAM)
            PACKET_BYTES = HEADER.size + BLOCK_SAMPLES * NUM_CH * 2
            print(f"stream: {MAGIC.decode()} = {NUM_MICS} mics{' + beam' if HAS_BEAM else ''}, {PACKET_BYTES} bytes/packet")
            return
        del buf[:-3]


def packets(ser, stats):
    """Yield (seq, pcm[48, NUM_CH]: mic 0..N-1, then beam if any) per packet. Resyncs on MAGIC if out of step."""
    buf = bytearray()
    last_data = time.monotonic()
    while True:
        data, last_data = read_some(ser, last_data)
        buf += data
        while True:
            i = buf.find(MAGIC)
            if i < 0:
                stats["skipped_bytes"] += max(len(buf) - 3, 0)
                del buf[:-3]                    # keep a possible partial MAGIC
                break
            if len(buf) - i < PACKET_BYTES:
                stats["skipped_bytes"] += i
                del buf[:i]
                break
            stats["skipped_bytes"] += i
            pkt = bytes(buf[i:i + PACKET_BYTES])
            del buf[:i + PACKET_BYTES]
            _, seq = HEADER.unpack_from(pkt)
            pcm = np.frombuffer(pkt, dtype="<i2", offset=HEADER.size)   # mics interleaved, then beam if any
            mics = pcm[:BLOCK_SAMPLES * NUM_MICS].reshape(BLOCK_SAMPLES, NUM_MICS)
            if HAS_BEAM:
                yield seq, np.column_stack([mics, pcm[BLOCK_SAMPLES * NUM_MICS:]])
            else:
                yield seq, mics.copy()


def receive(ser, seconds):
    """Collect `seconds` of audio. Missing blocks are filled with zeros so timing stays correct."""
    want = int(round(seconds * 1000))
    stats = {"skipped_bytes": 0, "gaps": 0, "missing": 0}
    blocks = []
    last = None
    for k, (seq, pcm) in enumerate(packets(ser, stats)):
        if k == WARMUP_PACKETS:
            stats["skipped_bytes"] = 0          # partial packet at port open is expected
        if k >= WARMUP_PACKETS:
            lost = (seq - last - 1) & 0xFFFFFFFF
            if lost:
                stats["gaps"] += 1
                stats["missing"] += lost
                blocks.extend([np.zeros_like(pcm)] * min(lost, want - len(blocks)))
            blocks.append(pcm)
            if len(blocks) >= want:
                break
        last = seq
    return np.concatenate(blocks[:want]), stats


def print_stats(stats, seconds):
    print(f"packets: {int(seconds * 1000)}   seq gaps: {stats['gaps']} ({stats['missing']} blocks missing)"
          f"   resync bytes: {stats['skipped_bytes']}")


def print_levels(audio):
    for c in range(NUM_CH):
        ch = audio[:, c].astype(float)
        name = f"mic {c}" if c < NUM_MICS else "beam "
        print(f"  {name}: rms {ch.std():8.1f}   peak {np.abs(ch).max():6.0f}")


def write_wav(path, samples):
    samples = np.ascontiguousarray(samples, dtype="<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(samples.shape[1] if samples.ndim == 2 else 1)
        w.setsampwidth(2)
        w.setframerate(FS)
        w.writeframes(samples.tobytes())


def cmd_rate(ser, seconds):
    time.sleep(0.2)
    ser.reset_input_buffer()
    n = 0
    t0 = time.monotonic()
    last_data = t0
    while (t := time.monotonic() - t0) < seconds:
        data, last_data = read_some(ser, last_data)
        n += len(data)
    print(f"{n:,} bytes in {t:.2f} s = {n / t:,.0f} bytes/s (expected {PACKET_BYTES * 1000:,})")


def cmd_check(ser, seconds):
    audio, stats = receive(ser, seconds)
    print_stats(stats, seconds)
    print_levels(audio)
    ok = stats["gaps"] == 0 and stats["skipped_bytes"] == 0
    print("PASS" if ok else "FAIL")


def cmd_record(ser, seconds, name):
    name = name or datetime.now().strftime("stream_%Y%m%d_%H%M%S")
    print(f"recording {seconds} s ...")
    audio, stats = receive(ser, seconds)
    print_stats(stats, seconds)
    print_levels(audio)

    CAPTURES.mkdir(parents=True, exist_ok=True)
    np.save(CAPTURES / f"{name}.npy", audio)
    write_wav(CAPTURES / f"{name}_{NUM_MICS}ch.wav", audio[:, :NUM_MICS])
    for m in range(NUM_MICS):
        write_wav(CAPTURES / f"{name}_mic{m}.wav", audio[:, m])
    if HAS_BEAM:
        write_wav(CAPTURES / f"{name}_beam.wav", audio[:, NUM_MICS])
    print(f"saved {CAPTURES / name}.npy and .wav files")


def cmd_tap(ser, seconds):
    """Every 0.25 s: if one mic is much louder than the rest (a tap or scratch on it), print which channel."""
    stats = {"skipped_bytes": 0, "gaps": 0, "missing": 0}
    window = []
    print(f"tap each mic in turn (Ctrl-C to stop, or after {seconds:.0f} s). Channel m must be mic m on the ring.")
    t_end = time.monotonic() + seconds
    for k, (_, pcm) in enumerate(packets(ser, stats)):
        if k < WARMUP_PACKETS:
            continue
        window.append(pcm[:, :NUM_MICS])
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
    p.add_argument("-o", "--out", help="file name for record (default: stream_<time>)")
    p.add_argument("-p", "--port", help="serial port (default: find the STM32 automatically)")
    args = p.parse_args()

    with open_port(args.port or find_port()) as ser:
        detect_format(ser)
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
