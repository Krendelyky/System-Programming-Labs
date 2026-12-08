#!/usr/bin/env python3
"""Grab a camera frame from the firmware console and save it as PNG.

usage: cam_snap.py OUT.png [--port /dev/ttyACM0] [--loop]

Sends "snap", prints the CAP,cam_snap line (capture timing and line counts)
and turns the IMG hex dump (160x120 grayscale, as the incident snapshot stores
it) into OUT.png plus a 4x enlarged copy OUT_view.png. --loop keeps grabbing
into the same files, e.g. while the lens is focused with a viewer open.
Needs pyserial and Pillow.
"""
import argparse
import sys
import time

import serial
from PIL import Image


def command(port, text, until, timeout):
    port.reset_input_buffer()
    port.write((text + "\r").encode())
    lines, t_end = [], time.time() + timeout
    while time.time() < t_end:
        raw = port.readline()
        if not raw:
            continue
        line = raw.decode(errors="replace").strip()
        lines.append(line)
        if any(line.startswith(u) for u in until):
            break
    return lines


def grab(port, out):
    lines = command(port, "snap", ["IMG_END", "CAP,cam_snap,FAIL"], 20)
    cap = [l for l in lines if l.startswith("CAP,cam_snap")]
    print(cap[0] if cap else "no CAP,cam_snap line received", flush=True)
    try:
        start = next(i for i, l in enumerate(lines) if l.startswith("IMG,"))
    except StopIteration:
        return False
    _, w, h = lines[start].split(",")
    w, h = int(w), int(h)
    rows = lines[start + 1:start + 1 + h]
    if len(rows) != h or any(len(r) != 2 * w for r in rows):
        print(f"broken dump: {len(rows)} rows, lengths {sorted(set(len(r) for r in rows))}")
        return False
    img = Image.frombytes("L", (w, h), bytes.fromhex("".join(rows)))
    img.save(out)
    img.resize((4 * w, 4 * h), Image.NEAREST).save(out.replace(".png", "_view.png"))
    px = img.tobytes()
    print(f"saved {out}: {w}x{h}, min={min(px)} max={max(px)} mean={sum(px) / len(px):.1f}",
          flush=True)
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--loop", action="store_true")
    a = ap.parse_args()

    with serial.Serial(a.port, 115200, timeout=0.5) as port:
        ok = grab(port, a.out)
        while a.loop:
            ok = grab(port, a.out)
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
