#!/usr/bin/env python3
"""Turn run logs (tools/run_log.py) into result tables for docs/metrics/.

usage: parse_log.py LOG... [--csv DIR]
       parse_log.py --compare BASE.log NEW.log

For every log prints a Markdown section: header of the run, task times
(STAT), CPU load (LOAD), counters (COUNT), RAM use (MEM) and events (EVT) with
min / avg / max / p99 of their value and the shortest interval between two
events of the same name. For the FreeRTOS firmware (LR4) also the CPU share
and stack of every OS task (TASK, STACK), the kernel heap (HEAP), the context
switch cost (SWITCH), tick cost (TICK), a summary of the last switch trace (TRACE) and the
experiment lines (EXP). For the QP/C firmware (LR5) the fill of the AO queues, the
event pools and the defer queues (QSTAT). With --csv the same tables also go to
DIR/<log name>_tasks.csv and DIR/<log name>_events.csv.

--compare prints one table set for two runs of the same scenario, such as the
super loop of LR3 against FreeRTOS of LR4: task times, load, counters, memory
and events of the first log next to those of the second and their difference.

Line formats and regular expressions: docs/contracts.md, section 6. If a log
holds several stats outputs, the last STAT and LOAD win (stats_reset starts
them anew). The COUNT counters are never reset in the firmware: with two or
more stats outputs the table shows the first, the last and their difference,
which is what happened during the run.
Only the standard library is used.
"""
import argparse
import csv
import math
import os
import re
import sys

EVT = re.compile(r"^EVT t_us=(\d+) name=([a-z0-9_]+)(?: boot=(\d+) value=(-?\d+))?$")
STAT = re.compile(r"^STAT name=([a-z0-9_]+) n=(\d+) min_us=(\d+) avg_us=(\d+) max_us=(\d+)"
                  r"(?: period_ms=(\d+) jit_max_us=(\d+) missed=(\d+))?$")
LOAD = re.compile(r"^LOAD pct=(\d+) max_pct=(\d+)$")
COUNT = re.compile(r"^COUNT((?: [a-z0-9_]+=\d+)+)$")
MEM = re.compile(r"^MEM((?: [a-z0-9_]+=\d+)+)$")
HEADER = re.compile(r"^# ([a-z_]+)=(.*)$")
# LR4 (docs/contracts.md, section 6). Names of kernel tasks hold a space.
RTOS = re.compile(r"^RTOS,OK,kernel=(\S+),tick_hz=(\d+),heap=(\d+)$")
HEAP = re.compile(r"^HEAP((?: [a-z0-9_]+=\d+)+)$")
TASKS = re.compile(r"^TASKS n=(\d+) t_us=(\d+)$")
OS_TASK = re.compile(r"^TASK name=(.+?) num=(\d+) prio=(\d+) state=([RYBSD]) cpu_us=(\d+) "
                     r"cpu_pct=(\d+\.\d)$")
STACK = re.compile(r"^STACK name=(.+?) size=(\d+) used=(\d+) free=(\d+)$")
TRACE = re.compile(r"^TRACE n=(\d+) span_us=(\d+) switches=(\d+)$")
SWITCH_TO = re.compile(r"^TRACE t_us=(\d+) task=(.+)$")
SWITCH = re.compile(r"^SWITCH((?: [a-z0-9_]+=\d+)+)$")
TICK = re.compile(r"^TICK((?: [a-z0-9_]+=\d+)+)$")
EXP = re.compile(r"^EXP,([a-z0-9_]+),(.+)$")
QSTAT = re.compile(r"^QSTAT kind=(queue|pool|defer) name=(\S+) len=(\d+) max_used=(\d+) "
                   r"min_free=(\d+)$")

TASK_FIELDS = ["name", "n", "min_us", "avg_us", "max_us", "period_ms", "jit_max_us", "missed"]
EVENT_FIELDS = ["name", "count", "value_min", "value_avg", "value_max", "value_p99",
                "gap_min_ms"]
CPU_FIELDS = ["name", "prio", "cpu_us", "cpu_pct"]
STACK_FIELDS = ["name", "size", "used", "free"]
TRACE_FIELDS = ["name", "runs", "time_us", "share_pct"]
QSTAT_FIELDS = ["kind", "name", "len", "max_used", "min_free", "fill_pct"]
EXP_FIELDS = ["experiment", "key", "count", "min", "avg", "max", "last"]


def pairs(text):
    return {k: int(v) for k, v in (p.split("=") for p in text.split())}


def parse(lines):
    """One run: header, last STAT per task, last LOAD, COUNT and MEM, all events."""
    run = {"header": {}, "tasks": {}, "load": None, "count": {}, "count_first": None,
           "mem": None, "events": [], "other": 0,
           "rtos": None, "heap": None, "snapshots": [], "stacks": {}, "trace": None,
           "switch": None, "tick": None, "exp": [], "qstat": {}}
    in_count = False
    for raw in lines:
        line = raw.rstrip("\r\n")
        if line.startswith("> ") and re.match(r"[A-Z]+[ ,]", line[2:]):
            line = line[2:]  # a record printed right after the console prompt
        is_count = COUNT.match(line) is not None
        if is_count and not in_count and run["count"]:
            # A new stats output: keep the first one for the difference.
            if run["count_first"] is None:
                run["count_first"] = dict(run["count"])
        in_count = is_count
        if m := HEADER.match(line):
            run["header"][m[1]] = m[2]
        elif line == "STAT,reset":
            run["tasks"] = {}
        elif m := STAT.match(line):
            values = [m[1]] + [int(v) if v is not None else None for v in m.groups()[1:]]
            run["tasks"][m[1]] = dict(zip(TASK_FIELDS, values))
        elif m := LOAD.match(line):
            run["load"] = {"pct": int(m[1]), "max_pct": int(m[2])}
        elif m := COUNT.match(line):
            run["count"].update(pairs(m[1]))
        elif m := MEM.match(line):
            run["mem"] = pairs(m[1])
        elif m := EVT.match(line):
            run["events"].append({"t_us": int(m[1]), "name": m[2],
                                  "boot": int(m[3]) if m[3] is not None else None,
                                  "value": int(m[4]) if m[4] is not None else None})
        elif m := RTOS.match(line):
            run["rtos"] = {"kernel": m[1], "tick_hz": int(m[2]), "heap": int(m[3])}
        elif m := HEAP.match(line):
            run["heap"] = pairs(m[1])
        elif m := TASKS.match(line):
            run["snapshots"].append({"t_us": int(m[2]), "tasks": {}})
        elif (m := OS_TASK.match(line)) and run["snapshots"]:
            run["snapshots"][-1]["tasks"][m[1]] = {"prio": int(m[3]), "cpu_us": int(m[5])}
        elif m := STACK.match(line):
            run["stacks"][m[1]] = {"name": m[1], "size": int(m[2]), "used": int(m[3]),
                                   "free": int(m[4])}
        elif m := TRACE.match(line):
            run["trace"] = {"span_us": int(m[2]), "switches": int(m[3]), "records": []}
        elif (m := SWITCH_TO.match(line)) and run["trace"]:
            run["trace"]["records"].append((int(m[1]), m[2]))
        elif m := SWITCH.match(line):
            run["switch"] = pairs(m[1])
        elif m := TICK.match(line):
            run["tick"] = pairs(m[1])
        elif m := QSTAT.match(line):
            run["qstat"][(m[1], m[2])] = {"kind": m[1], "name": m[2], "len": int(m[3]),
                                         "max_used": int(m[4]), "min_free": int(m[5])}
        elif m := EXP.match(line):
            values = dict(p.split("=", 1) for p in m[2].split(",") if "=" in p)
            run["exp"].append((m[1], values))
        elif line and not line.startswith("#"):
            run["other"] += 1
    return run


def p99(values):
    """Nearest-rank 99th percentile."""
    ordered = sorted(values)
    return ordered[max(0, math.ceil(0.99 * len(ordered)) - 1)]


def event_table(events):
    """One row per event name, in order of first appearance."""
    rows = []
    for name in dict.fromkeys(e["name"] for e in events):
        same = [e for e in events if e["name"] == name]
        values = [e["value"] for e in same if e["value"] is not None]
        times = [e["t_us"] for e in same]
        gaps = [(b - a) / 1000 for a, b in zip(times, times[1:]) if b >= a]
        row = {"name": name, "count": len(same), "value_min": None, "value_avg": None,
               "value_max": None, "value_p99": None,
               "gap_min_ms": round(min(gaps), 1) if gaps else None}
        if values:
            row.update(value_min=min(values), value_avg=round(sum(values) / len(values)),
                       value_max=max(values), value_p99=p99(values))
        rows.append(row)
    return rows


def cpu_table(snapshots):
    """CPU time per OS task between the first and the last tasks output, or since
    the start of the board if there is only one."""
    if not snapshots:
        return [], False
    last = snapshots[-1]
    first = snapshots[0] if len(snapshots) > 1 else {"t_us": 0, "tasks": {}}
    window = last["t_us"] - first["t_us"]
    rows = []
    for name, task in last["tasks"].items():
        used = task["cpu_us"] - first["tasks"].get(name, {}).get("cpu_us", 0)
        rows.append({"name": name, "prio": task["prio"], "cpu_us": used,
                     "cpu_pct": round(used * 100 / window, 1) if window > 0 else None})
    return rows, len(snapshots) > 1


def trace_table(trace):
    """How often each task got the CPU in the trace and for how long: a task has
    it until the next switch, so the last record only counts as a run."""
    records = trace["records"]
    rows = {}
    for i, (t, name) in enumerate(records):
        row = rows.setdefault(name, {"name": name, "runs": 0, "time_us": 0})
        row["runs"] += 1
        if i + 1 < len(records):
            row["time_us"] += records[i + 1][0] - t
    total = sum(r["time_us"] for r in rows.values())
    for r in rows.values():
        r["share_pct"] = round(r["time_us"] * 100 / total, 1) if total else None
    return sorted(rows.values(), key=lambda r: -r["time_us"])


def qstat_table(qstat):
    """The last QSTAT output: how full each queue or pool has been since the start
    of the board. A row that was filled to the end (min_free 0) is where the next
    event would have been lost or have reached Q_onError."""
    rows = []
    for r in qstat.values():
        rows.append(dict(r, fill_pct=round(r["max_used"] * 100 / r["len"]) if r["len"] else None))
    return rows


def exp_table(lines):
    """Every numeric key of every experiment: min, avg, max over its lines."""
    values = {}
    for name, keys in lines:
        for key, text in keys.items():
            if re.fullmatch(r"-?\d+", text):
                values.setdefault((name, key), []).append(int(text))
    return [{"experiment": name, "key": key, "count": len(v), "min": min(v),
             "avg": round(sum(v) / len(v)), "max": max(v), "last": v[-1]}
            for (name, key), v in values.items()]


def os_markdown(run):
    out = []
    if run["rtos"]:
        out += ["Ядро: FreeRTOS {kernel}, тік {tick_hz} Гц, heap {heap} байт".format(**run["rtos"]),
                ""]
    rows, between = cpu_table(run["snapshots"])
    if rows:
        title = "за прогін" if between else "від старту плати"
        out += [f"### Процесорний час задач ОС (TASK), {title}", ""]
        out += md_table(CPU_FIELDS, rows) + [""]
    if run["stacks"]:
        out += ["### Стеки задач (STACK), байти", ""]
        out += md_table(STACK_FIELDS, list(run["stacks"].values())) + [""]
    if run["heap"]:
        out += ["### Heap ядра (HEAP), байти", ""]
        out += md_table(list(run["heap"]), [run["heap"]]) + [""]
    if run["switch"]:
        out += ["### Перемикання задач (SWITCH)", ""]
        out += md_table(list(run["switch"]), [run["switch"]]) + [""]
    if run["tick"]:
        out += ["### Обробник тіку (TICK)", ""]
        out += md_table(list(run["tick"]), [run["tick"]]) + [""]
    if run["trace"] and run["trace"]["records"]:
        trace = run["trace"]
        out += [f"### Трасування (TRACE): {len(trace['records'])} перемикань за "
                f"{trace['span_us']} мкс", ""]
        out += md_table(TRACE_FIELDS, trace_table(trace)) + [""]
    if run["qstat"]:
        rows = qstat_table(run["qstat"])
        out += ["### Заповненість черг і пулів (QSTAT), від старту плати", ""]
        out += md_table(QSTAT_FIELDS, rows) + [""]
        full = [f"{r['kind']} {r['name']}" for r in rows if r["min_free"] == 0]
        if full:
            out += ["Заповнено до кінця: " + ", ".join(full) + ".", ""]
    if run["exp"]:
        out += ["### Експерименти (EXP)", ""]
        out += md_table(EXP_FIELDS, exp_table(run["exp"])) + [""]
    return out


def cell(v):
    return "–" if v is None else str(v)


def md_table(fields, rows):
    out = ["| " + " | ".join(fields) + " |", "|" + "---|" * len(fields)]
    out += ["| " + " | ".join(cell(r.get(f)) for f in fields) + " |" for r in rows]
    return out


def markdown(title, run):
    out = [f"## {title}", ""]
    for key in ("scenario", "git", "date", "cmd"):
        if key in run["header"]:
            out.append(f"- {key}: `{run['header'][key]}`")
    out.append("")
    if run["tasks"]:
        out += ["### Задачі (STAT), мкс", ""]
        out += md_table(TASK_FIELDS, list(run["tasks"].values()))
        out.append("")
    if run["load"]:
        out += [f"LOAD: останнє вікно {run['load']['pct']} %, найгірше {run['load']['max_pct']} %",
                ""]
    if run["count"] and run["count_first"] is not None:
        first = run["count_first"]
        out += ["### Лічильники (COUNT): на початку, наприкінці, за прогін", ""]
        out += md_table(["counter", "start", "end", "delta"],
                        [{"counter": k, "start": first.get(k), "end": v,
                          "delta": v - first[k] if k in first else None}
                         for k, v in run["count"].items()])
        out.append("")
    elif run["count"]:
        out += ["### Лічильники (COUNT), від старту плати", ""]
        out += md_table(["counter", "value"],
                        [{"counter": k, "value": v} for k, v in run["count"].items()])
        out.append("")
    if run["mem"]:
        out += ["### Пам'ять (MEM), байти", ""]
        out += md_table(list(run["mem"]), [run["mem"]])
        out.append("")
    if run["events"]:
        out += ["### Події (EVT)", ""]
        out += md_table(EVENT_FIELDS, event_table(run["events"]))
        out.append("")
    os_part = os_markdown(run)
    out += os_part
    if not (run["tasks"] or run["count"] or run["events"] or run["mem"] or os_part):
        out += ["Рядків вимірювань у лозі немає.", ""]
    return out


COMPARE_FIELDS = ["metric", "base", "new", "delta"]
COMPARED_STATS = ["n", "avg_us", "max_us", "jit_max_us", "missed"]


def metrics_of(run):
    """The numbers of a run as {group: {metric: value}}, for the comparison."""
    groups = {"STAT": {}, "LOAD": {}, "COUNT": {}, "MEM": {}, "EVT": {}}
    for name, task in run["tasks"].items():
        for field in COMPARED_STATS:
            if task.get(field) is not None:
                groups["STAT"][f"{name} {field}"] = task[field]
    groups["LOAD"] = dict(run["load"] or {})
    first = run["count_first"]
    for name, value in run["count"].items():
        # A maximum is not a counter: no difference to the start of the run.
        counted = first is not None and not name.endswith("_max_us")
        groups["COUNT"][name] = value - first.get(name, 0) if counted else value
    groups["MEM"] = dict(run["mem"] or {})
    if run["heap"]:
        groups["MEM"]["heap_used_peak"] = run["heap"]["total"] - run["heap"]["min_ever_free"]
    if "total" in run["stacks"]:
        groups["MEM"]["task_stacks_used"] = run["stacks"]["total"]["used"]
    for row in event_table(run["events"]):
        groups["EVT"][f"{row['name']} count"] = row["count"]
        if row["value_max"] is not None:
            groups["EVT"][f"{row['name']} value_max"] = row["value_max"]
    return groups


def compare(base, new):
    """Markdown tables of two parsed runs; a metric one of them lacks shows as a dash."""
    out = []
    a, b = metrics_of(base), metrics_of(new)
    for key in ("scenario", "git", "date"):
        out.append(f"- {key}: `{base['header'].get(key, '?')}` → `{new['header'].get(key, '?')}`")
    out.append("")
    for group in a:
        names = list(dict.fromkeys(list(a[group]) + list(b[group])))
        if not names:
            continue
        rows = []
        for name in names:
            x, y = a[group].get(name), b[group].get(name)
            delta = None if x is None or y is None else f"{y - x:+d}"
            rows.append({"metric": name, "base": x, "new": y, "delta": delta})
        out += [f"### {group}", ""] + md_table(COMPARE_FIELDS, rows) + [""]
    return out


def write_csv(path, fields, rows):
    with open(path, "w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        w.writerows(rows)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--csv", metavar="DIR", help="also write the tables as CSV here")
    ap.add_argument("--compare", action="store_true",
                    help="compare exactly two logs: base first")
    args = ap.parse_args(argv)
    if args.compare and len(args.logs) != 2:
        ap.error("--compare needs two logs")
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")  # the Windows console is not UTF-8
    if args.compare:
        runs = []
        for path in args.logs:
            with open(path, encoding="utf-8", errors="replace") as f:
                runs.append(parse(f))
        print("\n".join(compare(*runs)))
        return 0
    for path in args.logs:
        with open(path, encoding="utf-8", errors="replace") as f:
            run = parse(f)
        name = os.path.splitext(os.path.basename(path))[0]
        print("\n".join(markdown(name, run)))
        if args.csv:
            os.makedirs(args.csv, exist_ok=True)
            write_csv(os.path.join(args.csv, name + "_tasks.csv"), TASK_FIELDS,
                      list(run["tasks"].values()))
            write_csv(os.path.join(args.csv, name + "_events.csv"), EVENT_FIELDS,
                      event_table(run["events"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
