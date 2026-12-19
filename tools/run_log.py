#!/usr/bin/env python3
"""Record one measurement run from the firmware console into a log file.

usage: run_log.py SCENARIO [--port /dev/ttyACM0] [--duration 60]
                  [--send CMD]... [--flood N] [--out docs/metrics/logs]

Writes docs/metrics/logs/<SCENARIO>_<date>_<time>.log. The first lines are a
header that starts with '#': scenario, git hash of the working tree (the
firmware does not print its own yet, docs/contracts.md section 6), port and
the command line. Every console line follows unchanged, so the regular
expressions of docs/contracts.md apply to it as they are.

The run: tasks, stats_reset and stats (the COUNT counters are not reset, so
parse_log.py takes the difference to this first output), the --send commands
one by one, --flood N copies of "config" without pauses (console flood
scenario), then --duration seconds of listening, then stats, mem, tasks and
qstat at the end. Before the final commands an empty line and a pause let the console
finish what the flood left in its receive buffer, so stats is not glued to a
half command. Needs pyserial.
"""
import argparse
import datetime
import os
import shlex
import subprocess
import sys
import time

# "tasks" exists since LR4; older firmware answers "unknown command". It stops
# the scheduler to scan the stacks, so it comes before stats_reset.
START = ["tasks", "stats_reset", "stats"]
# "qstat" exists since LR5; the firmware of LR3 and LR4 answers "unknown command".
FINISH = ["stats", "mem", "tasks", "qstat"]
FLOOD_COMMAND = "config"
SETTLE_S = 2.0


def git_hash():
    """Short hash of HEAD, with -dirty if the working tree has changes."""
    try:
        head = subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True,
                              text=True, check=True).stdout.strip()
        dirty = subprocess.run(["git", "status", "--porcelain", "--untracked-files=no"],
                               capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"
    return head + ("-dirty" if dirty else "")


def header(scenario, port, argv, now):
    return [
        f"# scenario={scenario}",
        f"# git={git_hash()}",
        f"# date={now.isoformat(timespec='seconds')}",
        f"# port={port}",
        "# cmd=" + " ".join(shlex.quote(a) for a in argv),
    ]


def log_path(out_dir, scenario, now):
    return os.path.join(out_dir, f"{scenario}_{now:%Y%m%d_%H%M%S}.log")


class Recorder:
    """Copies every console line into the log file (and to stdout with --echo)."""

    def __init__(self, port, log, echo):
        self.port, self.log, self.echo = port, log, echo
        self.pending = b""

    def pump(self, seconds):
        t_end = time.monotonic() + seconds
        while time.monotonic() < t_end:
            chunk = self.port.read(self.port.in_waiting or 1)
            if not chunk:
                continue
            self.pending += chunk
            *lines, self.pending = self.pending.split(b"\n")
            for raw in lines:
                line = raw.decode(errors="replace").rstrip("\r")
                self.log.write(line + "\n")
                if self.echo:
                    print(line, flush=True)
        self.log.flush()

    def send(self, text, wait):
        self.port.write((text + "\r").encode())
        self.pump(wait)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("scenario", help="name of the run, e.g. S1, S2, S3, stress_button")
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--duration", type=float, default=60.0, help="seconds of listening")
    ap.add_argument("--send", action="append", default=[], metavar="CMD",
                    help="console command sent after stats_reset (repeatable)")
    ap.add_argument("--flood", type=int, default=0, metavar="N",
                    help=f'send N "{FLOOD_COMMAND}" commands without pauses')
    ap.add_argument("--out", default=os.path.join("docs", "metrics", "logs"))
    ap.add_argument("--echo", action="store_true", help="print the console lines too")
    args = ap.parse_args(argv)

    import serial  # only needed for a real run

    now = datetime.datetime.now()
    os.makedirs(args.out, exist_ok=True)
    path = log_path(args.out, args.scenario, now)
    with serial.Serial(args.port, args.baud, timeout=0.05) as port, \
            open(path, "w", encoding="utf-8", newline="\n") as log:
        for line in header(args.scenario, args.port, ["run_log.py"] + argv, now):
            log.write(line + "\n")
        rec = Recorder(port, log, args.echo)
        port.reset_input_buffer()
        for cmd in START + args.send:
            rec.send(cmd, 0.5)
        if args.flood:
            port.write(((FLOOD_COMMAND + "\r") * args.flood).encode())
        rec.pump(args.duration)
        rec.send("", SETTLE_S)  # ends a command the flood left half typed
        for cmd in FINISH:
            rec.send(cmd, 1.0)
    print(f"saved {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
