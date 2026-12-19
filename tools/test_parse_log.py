#!/usr/bin/env python3
"""Tests of parse_log.py and the offline parts of run_log.py.

    python3 tools/test_parse_log.py
"""
import contextlib
import datetime
import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import mem_components  # noqa: E402
import parse_log  # noqa: E402
import run_log  # noqa: E402

# Lines in the exact format the firmware prints (tests/test_cli.c, test_app.c).
LOG = """\
# scenario=S2
# git=4e2e669
# date=2026-12-07T14:00:00
STAT name=accel n=100 min_us=900 avg_us=950 max_us=1000 period_ms=10 jit_max_us=50 missed=0
STAT,reset
> stats
STAT name=accel n=6000 min_us=910 avg_us=960 max_us=1450 period_ms=10 jit_max_us=420 missed=2
STAT name=console n=12 min_us=30 avg_us=5000 max_us=106000 period_ms=0 jit_max_us=0 missed=0
STAT name=loop n=90000 min_us=12 avg_us=600 max_us=106500
LOAD pct=18 max_pct=76
COUNT sensor_errors=0 events_dropped=0 rx_lost=354
COUNT button_presses=3 button_handled=2 button_lost=1 button_bounces=0 button_latency_max_us=400000
MEM static=61234 heap=0 stack_reserved=1024 stack_used=2104 stack_free=63000
EVT t_us=1000000 name=button boot=7 value=12000
EVT t_us=1500000 name=shock boot=7 value=3500
EVT t_us=1501000 name=capture_done
EVT t_us=2000000 name=button boot=7 value=400000
EVT t_us=2600000 name=button boot=7 value=200
CFG,OK,mode=cargo,armed=1,sealed=0
"""


# A map as arm-none-eabi-ld writes it, cut down.
MAP = """\
Discarded input sections
 .text.unused   0x00000000       0x99 build/app.o

Linker script and memory map

.text           0x08000198      0x100
 *(.text*)
 .text.app_start
                0x08000198       0x40 build/app.o
 .text.xQueueSend  0x080001d8       0x30 build/queue.o
                0x080001d8                xQueueSend
 *fill*         0x08000208        0x4
 .text          0x0800020c       0x20 /usr/lib/arm-none-eabi/newlib/libc_nano.a(lib_a-memcpy.o)

.data           0x20000000        0x8 load address 0x08000298
 .data.sched    0x20000000        0x8 build/app.o

._user_heap_stack
                0x20008018      0xa00
 *fill*         0x20008018      0xa00

.bss            0x20000008     0x8010
 .bss.ucHeap    0x20000008     0x8000 build/heap_4.o
 .bss.rx        0x20008008       0x10 build/board.o

.debug_info     0x00000000     0x1000
 .debug_info    0x00000000     0x1000 build/app.o
"""
OBJECTS = {"app.o": "App", "queue.o": "FreeRTOS", "heap_4.o": "FreeRTOS", "board.o": "Platform"}


class MemComponentsTest(unittest.TestCase):
    def test_cmsis_templates_do_not_take_over_project_files(self):
        with tempfile.TemporaryDirectory() as root:
            for path in ("Core/Src/system.c", "startup.s",
                         "Drivers/CMSIS/Templates/system.c", "Drivers/CMSIS/Templates/startup.s",
                         "Middlewares/FreeRTOS/examples/system.c"):
                os.makedirs(os.path.dirname(os.path.join(root, path)), exist_ok=True)
                open(os.path.join(root, path), "w").close()
            self.assertEqual(mem_components.sources(root),
                             {"system.o": "Core (CubeMX)", "startup.o": "Core (CubeMX)"})

    def sizes(self):
        return mem_components.parse_map(io.StringIO(MAP), OBJECTS)

    def test_flash_and_ram_by_component(self):
        sizes = self.sizes()
        self.assertEqual(sizes["App"], [0x48, 0x8])  # code and initialised data
        self.assertEqual(sizes["FreeRTOS"], [0x30, 0])
        self.assertEqual(sizes["Platform"], [0, 0x10])
        self.assertEqual(sizes["newlib (libc, libm)"], [0x20, 0])
        self.assertEqual(sizes["alignment"], [4, 0])
        self.assertEqual(sizes["main stack reserve"], [0, 0xa00])

    def test_kernel_by_object_file(self):
        kernel = {}
        mem_components.parse_map(io.StringIO(MAP), OBJECTS, kernel)
        self.assertEqual(kernel, {"queue.o": [0x30, 0]})  # ucHeap is not in it

    def test_heap_is_shown_apart_from_the_kernel(self):
        self.assertEqual(self.sizes()["kernel heap (ucHeap)"], [0, 0x8000])

    def test_total_leaves_out_discarded_and_debug_sections(self):
        last = mem_components.table(self.sizes())[-1].split()
        self.assertEqual(last, ["total", str(0x40 + 0x30 + 4 + 0x20 + 8), str(8 + 0x8010 + 0xa00)])


def run_of(text=LOG):
    return parse_log.parse(io.StringIO(text))


# The lines of the FreeRTOS firmware (tests/test_cli.c, Platform/experiments.c).
OS_LOG = """\
RTOS,OK,kernel=V11.3.3,tick_hz=1000,heap=32768
TASKS n=2 t_us=10000000
TASK name=imu num=1 prio=6 state=B cpu_us=1500000 cpu_pct=15.0
TASK name=Tmr Svc num=2 prio=7 state=B cpu_us=100 cpu_pct=0.0
MEM static=61234 heap=0 stack_reserved=1024 stack_used=180 stack_free=63000
HEAP total=32768 free=9000 min_ever_free=8000
TRACE n=3 span_us=1000 switches=77
TRACE t_us=0 task=imu
TRACE t_us=800 task=IDLE
TRACE t_us=1000 task=imu
SWITCH n=100 min_cycles=100 avg_cycles=101 max_cycles=200 min_ns=1190 avg_ns=1202 max_ns=2380
TICK n=1000 min_cycles=100 avg_cycles=180 max_cycles=400 avg_ns=2142 max_ns=4761 cpu_ppm=2142
EXP,inversion_mutex,build
EXP,inversion_mutex,lock=mutex,high_wait_us=18000,mid_prev_us=118000
EXP,inversion_mutex,lock=mutex,high_wait_us=20000,mid_prev_us=118000
TASKS n=2 t_us=20000000
TASK name=imu num=1 prio=6 state=B cpu_us=3300000 cpu_pct=16.5
TASK name=Tmr Svc num=2 prio=7 state=B cpu_us=100 cpu_pct=0.0
STACK name=imu size=1536 used=736 free=800
STACK name=total size=1536 used=736 free=800
QSTAT kind=queue name=imu len=8 max_used=3 min_free=5
QSTAT kind=queue name=controller len=16 max_used=16 min_free=0
QSTAT kind=pool name=small len=32 max_used=9 min_free=23
QSTAT kind=defer name=journal len=4 max_used=0 min_free=4
"""


class CompareTest(unittest.TestCase):
    def test_numbers_side_by_side_with_their_difference(self):
        base = run_of()
        new = run_of(LOG.replace("max_us=1450", "max_us=950").replace("MEM static=61234",
                                                                      "MEM static=70000"))
        text = "\n".join(parse_log.compare(base, new))
        self.assertIn("| accel max_us | 1450 | 950 | -500 |", text)
        self.assertIn("| static | 61234 | 70000 | +8766 |", text)

    def test_a_metric_of_one_run_only_shows_as_a_dash(self):
        text = "\n".join(parse_log.compare(run_of(), run_of(OS_LOG)))
        self.assertIn("| heap_used_peak | – | 24768 | – |", text)
        self.assertIn("| task_stacks_used | – | 736 | – |", text)

    def test_cli_needs_two_logs(self):
        with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
            parse_log.main(["--compare", "one.log"])


class OsLinesTest(unittest.TestCase):
    def test_cpu_share_is_taken_between_the_first_and_last_tasks_output(self):
        rows, between = parse_log.cpu_table(run_of(OS_LOG)["snapshots"])
        self.assertTrue(between)
        self.assertEqual(rows[0], {"name": "imu", "prio": 6, "cpu_us": 1800000,
                                   "cpu_pct": 18.0})
        self.assertEqual(rows[1]["name"], "Tmr Svc")

    def test_one_tasks_output_is_since_the_start(self):
        rows, between = parse_log.cpu_table(run_of(OS_LOG)["snapshots"][:1])
        self.assertFalse(between)
        self.assertEqual(rows[0]["cpu_pct"], 15.0)

    def test_kernel_heap_switch_and_stacks(self):
        run = run_of(OS_LOG)
        self.assertEqual(run["rtos"]["tick_hz"], 1000)
        self.assertEqual(run["heap"]["min_ever_free"], 8000)
        self.assertEqual(run["switch"]["avg_ns"], 1202)
        self.assertEqual(run["tick"]["cpu_ppm"], 2142)
        self.assertEqual(run["stacks"]["total"]["used"], 736)
        self.assertEqual(run["other"], 0)

    def test_trace_time_goes_to_the_task_until_the_next_switch(self):
        rows = parse_log.trace_table(run_of(OS_LOG)["trace"])
        self.assertEqual(rows[0], {"name": "imu", "runs": 2, "time_us": 800,
                                   "share_pct": 80.0})
        self.assertEqual(rows[1]["time_us"], 200)

    def test_experiment_numbers(self):
        rows = parse_log.exp_table(run_of(OS_LOG)["exp"])
        wait = next(r for r in rows if r["key"] == "high_wait_us")
        self.assertEqual((wait["count"], wait["min"], wait["avg"], wait["max"]),
                         (2, 18000, 19000, 20000))
        self.assertFalse(any(r["key"] == "lock" for r in rows))

    def test_qstat_rows_and_fill(self):
        run = run_of(OS_LOG)
        self.assertEqual(run["other"], 0)
        rows = {(r["kind"], r["name"]): r for r in parse_log.qstat_table(run["qstat"])}
        self.assertEqual(len(rows), 4)
        self.assertEqual(rows[("queue", "imu")]["fill_pct"], 38)
        self.assertEqual(rows[("pool", "small")]["max_used"], 9)
        self.assertEqual(rows[("defer", "journal")]["fill_pct"], 0)

    def test_the_last_qstat_output_wins(self):
        text = OS_LOG + "QSTAT kind=queue name=imu len=8 max_used=6 min_free=2\n"
        rows = parse_log.qstat_table(run_of(text)["qstat"])
        self.assertEqual(next(r for r in rows if r["name"] == "imu")["max_used"], 6)
        self.assertEqual(len(rows), 4)

    def test_a_full_queue_is_named_under_the_table(self):
        text = "\n".join(parse_log.markdown("S3", run_of(OS_LOG)))
        self.assertIn("Заповнено до кінця: queue controller.", text)
        quiet = "\n".join(parse_log.markdown("S3", run_of(
            "QSTAT kind=queue name=imu len=8 max_used=3 min_free=5\n")))
        self.assertNotIn("Заповнено до кінця", quiet)

    def test_markdown_has_the_os_sections(self):
        text = "\n".join(parse_log.markdown("S1", run_of(OS_LOG)))
        for title in ("TASK", "STACK", "HEAP", "SWITCH", "TICK", "TRACE", "EXP", "QSTAT"):
            self.assertIn(f"({title})", text)


class ParseTest(unittest.TestCase):
    def test_header(self):
        self.assertEqual(run_of()["header"]["git"], "4e2e669")
        self.assertEqual(run_of()["header"]["scenario"], "S2")

    def test_stats_reset_drops_the_earlier_block(self):
        tasks = run_of()["tasks"]
        self.assertEqual(list(tasks), ["accel", "console", "loop"])
        self.assertEqual(tasks["accel"]["n"], 6000)
        self.assertEqual(tasks["accel"]["missed"], 2)
        self.assertIsNone(tasks["loop"]["period_ms"])

    def test_load_count_mem(self):
        run = run_of()
        self.assertEqual(run["load"], {"pct": 18, "max_pct": 76})
        self.assertEqual(run["count"]["rx_lost"], 354)
        self.assertEqual(run["count"]["button_lost"], 1)
        self.assertEqual(run["mem"]["stack_used"], 2104)

    def test_count_difference_between_stats_outputs(self):
        log = ("COUNT rx_lost=10 button_presses=5\n"
               "STAT name=loop n=1 min_us=1 avg_us=1 max_us=1\n"
               "COUNT rx_lost=15 button_presses=9 snap_taken=1\n")
        run = run_of(log)
        self.assertEqual(run["count_first"], {"rx_lost": 10, "button_presses": 5})
        text = "\n".join(parse_log.markdown("x", run))
        self.assertIn("| rx_lost | 10 | 15 | 5 |", text)
        self.assertIn("| button_presses | 5 | 9 | 4 |", text)
        self.assertIn("| snap_taken | – | 1 | – |", text)

    def test_single_stats_output_has_no_difference(self):
        text = "\n".join(parse_log.markdown("x", run_of()))
        self.assertIn("### Лічильники (COUNT), від старту плати", text)
        self.assertIsNone(run_of()["count_first"])

    def test_events_and_unparsed_lines(self):
        run = run_of()
        self.assertEqual(len(run["events"]), 5)
        self.assertIsNone(run["events"][2]["value"])
        self.assertEqual(run["other"], 2)  # "> stats" and the CFG line

    def test_record_after_the_prompt_is_not_lost(self):
        run = parse_log.parse(["> EVT t_us=5 name=door boot=1 value=161",
                               "> STAT name=accel n=5 min_us=1 avg_us=2 max_us=3 period_ms=10 "
                               "jit_max_us=4 missed=0", "> stats"])
        self.assertEqual([e["name"] for e in run["events"]], ["door"])
        self.assertEqual(run["tasks"]["accel"]["n"], 5)
        self.assertEqual(run["other"], 1)  # the echoed command

    def test_event_table(self):
        rows = {r["name"]: r for r in parse_log.event_table(run_of()["events"])}
        b = rows["button"]
        self.assertEqual((b["count"], b["value_min"], b["value_max"]), (3, 200, 400000))
        self.assertEqual(b["value_avg"], round((12000 + 400000 + 200) / 3))
        self.assertEqual(b["value_p99"], 400000)
        self.assertEqual(b["gap_min_ms"], 600.0)
        self.assertIsNone(rows["capture_done"]["value_min"])
        self.assertIsNone(rows["shock"]["gap_min_ms"])

    def test_p99_nearest_rank(self):
        self.assertEqual(parse_log.p99(list(range(1, 101))), 99)
        self.assertEqual(parse_log.p99([5]), 5)

    def test_markdown(self):
        text = "\n".join(parse_log.markdown("S2_run", run_of()))
        self.assertIn("## S2_run", text)
        self.assertIn("| accel | 6000 | 910 | 960 | 1450 | 10 | 420 | 2 |", text)
        self.assertIn("| loop | 90000 | 12 | 600 | 106500 | – | – | – |", text)
        self.assertIn("LOAD: останнє вікно 18 %, найгірше 76 %", text)
        self.assertIn("| button | 3 | 200 | 137400 | 400000 | 400000 | 600.0 |", text)

    def test_empty_log(self):
        text = "\n".join(parse_log.markdown("empty", run_of("> help\n")))
        self.assertIn("Рядків вимірювань у лозі немає.", text)

    def test_main_writes_csv(self):
        with tempfile.TemporaryDirectory() as d:
            log = os.path.join(d, "S2_x.log")
            with open(log, "w", encoding="utf-8") as f:
                f.write(LOG)
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(parse_log.main([log, "--csv", d]), 0)
            self.assertIn("## S2_x", out.getvalue())
            with open(os.path.join(d, "S2_x_tasks.csv"), encoding="utf-8") as f:
                self.assertEqual(f.readline().strip(), ",".join(parse_log.TASK_FIELDS))
                self.assertEqual(len(f.readlines()), 3)
            with open(os.path.join(d, "S2_x_events.csv"), encoding="utf-8") as f:
                self.assertEqual(len(f.readlines()), 4)  # header + 3 names


class RunLogTest(unittest.TestCase):
    def test_header_and_path(self):
        now = datetime.datetime(2026, 12, 7, 14, 5, 9)
        lines = run_log.header("S1", "COM5", ["run_log.py", "S1", "--send", "arm x"], now)
        self.assertEqual(lines[0], "# scenario=S1")
        self.assertTrue(lines[1].startswith("# git="))
        self.assertEqual(lines[4], "# cmd=run_log.py S1 --send 'arm x'")
        self.assertEqual(run_log.log_path("out", "S1", now),
                         os.path.join("out", "S1_20261207_140509.log"))
        # The header is what parse_log reads back.
        run = parse_log.parse(io.StringIO("\n".join(lines)))
        self.assertEqual(run["header"]["scenario"], "S1")


if __name__ == "__main__":
    unittest.main()
