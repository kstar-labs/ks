#!/usr/bin/env python3
"""Compile, link and run the syscall-lab STB single header.

The check uses a freestanding minimal host and no libc. It verifies:
  * implementation TU compiles all host-mode sources with all feature gates;
  * declaration-only TU can include the header twice;
  * the linked binary executes getpid/getuid/uname/statfs through syscall_handler;
  * no unresolved libc/memcpy symbols remain.
"""
from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "dist" / "syscall_lab.h"
CHECK_DIR = ROOT / "tests" / "stb_check"

COMPILE_FLAGS = [
    "-std=gnu11",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-tree-loop-distribute-patterns",
    "-fno-stack-protector",
    "-fno-pic",
    "-fno-pie",
    "-mno-red-zone",
    "-mno-mmx",
    "-mno-sse",
    "-mno-sse2",
    "-mno-80387",
    "-nostdinc",
    "-DSYSCALL_LAB_ENABLE_FS=1",
    "-DSYSCALL_LAB_ENABLE_PROC_CREATE=1",
    "-DSYSCALL_LAB_ENABLE_EXEC=1",
    "-DSYSCALL_LAB_ENABLE_NET=1",
    "-DSYSCALL_LAB_PROVIDE_STRING=1",
]


def compiler() -> str:
    return os.environ.get("CC", "gcc")


def run(cmd: list[str]) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(cmd, cwd=ROOT, text=True, capture_output=True)
    if result.returncode != 0:
        print("single-header check: command failed:", " ".join(cmd), file=sys.stderr)
        if result.stdout:
            print(result.stdout, file=sys.stderr)
        if result.stderr:
            print(result.stderr, file=sys.stderr)
        raise SystemExit(1)
    return result


def main() -> int:
    if not HEADER.is_file():
        print(
            "single-header check: dist/syscall_lab.h is missing; "
            "run 'make single-header' first",
            file=sys.stderr,
        )
        return 1

    with tempfile.TemporaryDirectory(prefix="syscall-lab-single-header-") as tmp:
        tmp_path = Path(tmp)
        include = f"-I{HEADER.parent}"

        objects: list[Path] = []
        for source in ("impl.c", "entry.c", "decl_probe.c"):
            obj = tmp_path / f"{source}.o"
            run(
                [
                    compiler(),
                    *COMPILE_FLAGS,
                    include,
                    "-c",
                    str(CHECK_DIR / source),
                    "-o",
                    str(obj),
                ]
            )
            objects.append(obj)

        entry_obj = tmp_path / "entry.S.o"
        run(
            [
                compiler(),
                "-c",
                str(CHECK_DIR / "entry.S"),
                "-o",
                str(entry_obj),
            ]
        )
        objects.append(entry_obj)

        # Advanced mode: the host provides types/arch/trap_frame_t itself.
        host_shim_obj = tmp_path / "host_shim_probe.o"
        run(
            [
                compiler(),
                *COMPILE_FLAGS,
                include,
                f"-I{ROOT / 'tests' / 'fake_host' / 'include'}",
                "-c",
                str(CHECK_DIR / "host_shim_probe.c"),
                "-o",
                str(host_shim_obj),
            ]
        )

        binary = tmp_path / "check-link"
        run(
            [
                compiler(),
                "-nostdlib",
                "-nostartfiles",
                "-nodefaultlibs",
                "-no-pie",
                "-Wl,-e,_start",
                "-o",
                str(binary),
                *[str(obj) for obj in objects],
            ]
        )

        result = subprocess.run([str(binary)], cwd=ROOT, capture_output=True, text=True)
        if result.returncode != 0:
            print(
                f"single-header check: runtime smoke failed (exit {result.returncode})",
                file=sys.stderr,
            )
            if result.stdout:
                print(result.stdout, file=sys.stderr)
            if result.stderr:
                print(result.stderr, file=sys.stderr)
            return 1

    print(f"single-header check: OK ({HEADER.relative_to(ROOT)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
