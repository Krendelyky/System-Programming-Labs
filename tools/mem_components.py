#!/usr/bin/env python3
"""Flash and RAM of a firmware build by component, from the linker map.

usage: mem_components.py FIRMWARE_ELF_MAP [--src firmware]

The map lists what survived --gc-sections, so the sums are what is really in the
image (the sizes of the .o files are not). An object belongs to the folder of its
source: App, Devices, Platform, Core, Drivers (ST HAL), Middlewares/FreeRTOS;
libraries count as newlib or libgcc. The kernel heap and the snapshot buffers are
shown apart, they are most of the RAM. The map lists merged strings before they
are merged, so the flash total can be some tens of bytes above the image. A second
table splits the kernel into its object files (tasks.o, queue.o, port.o, heap_4.o
and so on; the heap array itself is not counted there). Only the standard library
is used.
"""
import argparse
import os
import re
import sys

FLASH_SECTIONS = (".isr_vector", ".text", ".rodata", ".ARM", ".preinit_array",
                  ".init_array", ".fini_array", ".data")
RESERVE = "._user_heap_stack"
RAM_SECTIONS = (".data", ".bss", RESERVE)

OUTPUT = re.compile(r"^(\.[A-Za-z_][\w.]*)")
# An input section, "name address size object"; a long name takes its own line.
INPUT = re.compile(r"^ (\S+)\s+0x[0-9a-f]+\s+0x([0-9a-f]+)\s+(\S.*)$")
NAME_ONLY = re.compile(r"^ (\.\S+|COMMON)$")
REST = re.compile(r"^\s+0x[0-9a-f]+\s+0x([0-9a-f]+)\s+(\S.*)$")
FILL = re.compile(r"^ \*fill\*\s+0x[0-9a-f]+\s+0x([0-9a-f]+)")

FOLDERS = [("Middlewares", "FreeRTOS"), ("Drivers", "ST HAL, CMSIS"), ("Platform", "Platform"),
           ("Devices", "Devices"), ("App", "App"), ("Core", "Core (CubeMX)")]


def sources(src_dir):
    """{object name: component} from the source tree."""
    found = {}
    for root, dirs, files in os.walk(src_dir):
        # CMSIS templates and the FreeRTOS examples hold files named like those of
        # the project (system_*.c, main.c); they are never built.
        dirs[:] = [d for d in dirs if d not in ("Templates", "examples")]
        parts = os.path.relpath(root, src_dir).split(os.sep)
        if parts[0].startswith("build"):
            continue
        for name in files:
            stem, ext = os.path.splitext(name)
            if ext not in (".c", ".s"):
                continue
            for folder, component in FOLDERS:
                if parts[0] == folder:
                    found[stem + ".o"] = component
            if parts == ["."] and ext == ".s":
                found[stem + ".o"] = "Core (CubeMX)"
    return found


def component_of(obj, section, objects):
    if section in (".bss.ucHeap",):
        return "kernel heap (ucHeap)"
    if section in (".bss.snapshot", ".bss.snap_buf"):
        return "snapshot buffers"
    if "(" in obj:  # path/libc_nano.a(lib_a-memcpy.o)
        library = os.path.basename(obj.split("(")[0])
        return "libgcc" if library.startswith("libgcc") else "newlib (libc, libm)"
    name = os.path.basename(obj)
    if name.startswith("crt") or "arm-none-eabi" in obj:
        return "libgcc"
    return objects.get(name, "other")


def parse_map(lines, objects, kernel=None):
    """{component: [flash bytes, RAM bytes]}; kernel, if given, is filled with the
    same pair for every object file of FreeRTOS."""
    sizes = {}
    output, pending, started = None, None, False
    for raw in lines:
        line = raw.rstrip("\r\n")
        if not started:
            started = line.startswith("Linker script and memory map")
            continue
        if m := OUTPUT.match(line):
            output, pending = m[1], None
            continue
        if line and not line.startswith(" "):
            if not line.startswith("."):
                output = None
            continue
        obj = None
        in_flash, in_ram = output in FLASH_SECTIONS, output in RAM_SECTIONS
        if not (in_flash or in_ram):
            continue
        if output == RESERVE:
            # Only padding: the space the linker script keeps for MSP and newlib.
            if m := FILL.match(line):
                row = sizes.setdefault("main stack reserve", [0, 0])
                row[1] += int(m[1], 16)
            continue
        if m := FILL.match(line):
            component, size = "alignment", int(m[1], 16)
        elif m := INPUT.match(line):
            obj = m[3]
            component, size = component_of(obj, m[1], objects), int(m[2], 16)
            pending = None
        elif m := NAME_ONLY.match(line):
            pending = m[1]
            continue
        elif pending and (m := REST.match(line)):
            obj = m[2]
            component, size = component_of(obj, pending, objects), int(m[1], 16)
            pending = None
        else:
            continue
        row = sizes.setdefault(component, [0, 0])
        row[0] += size if in_flash else 0
        row[1] += size if in_ram else 0
        if kernel is not None and component == "FreeRTOS":
            part = kernel.setdefault(os.path.basename(obj), [0, 0])
            part[0] += size if in_flash else 0
            part[1] += size if in_ram else 0
    return sizes


def table(sizes, title="component"):
    rows = sorted(sizes.items(), key=lambda kv: (-(kv[1][0] + kv[1][1]), kv[0]))
    out = [f"{title:<24}{'flash':>8}{'RAM':>8}"]
    out += [f"{name:<24}{flash:>8}{ram:>8}" for name, (flash, ram) in rows if flash or ram]
    out.append(f"{'total':<24}{sum(v[0] for v in sizes.values()):>8}"
               f"{sum(v[1] for v in sizes.values()):>8}")
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("map")
    ap.add_argument("--src", default="firmware", help="folder with the sources")
    args = ap.parse_args(argv)
    with open(args.map, encoding="utf-8", errors="replace") as f:
        kernel = {}
        sizes = parse_map(f, sources(args.src), kernel)
    print("\n".join(table(sizes)))
    if kernel:
        print()
        print("\n".join(table(kernel, "FreeRTOS object")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
