#!/usr/bin/env python3
"""Compile, link and run the ks STB single header.

The check uses a freestanding minimal host and no libc. It verifies:
  * implementation TU compiles all host-mode sources with all feature gates;
  * declaration-only TU can include the header twice;
  * the linked binary executes getpid/getuid/uname/statfs through ks_handler;
  * no unresolved libc/memcpy symbols remain;
  * the same header compiles for AArch64 with the default prelude and with
    KS_HOST_SHIM (compile-only; AArch64 binaries are not run).
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "build" / "single-header" / "ks.h"


def ktypes_include() -> Path:
    raw = os.environ.get("KTYPES_INCLUDE")
    path = Path(raw) if raw else ROOT.parent / "ktypes" / "include"
    if not path.is_absolute():
        path = ROOT / path
    return path.resolve()


def kproc_include() -> Path:
    raw = os.environ.get("KPROC_INCLUDE")
    path = Path(raw) if raw else ROOT.parent / "kproc" / "include"
    if not path.is_absolute():
        path = ROOT / path
    return path.resolve()


KTYPES_INCLUDE = ktypes_include()
KPROC_INCLUDE = kproc_include()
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
    "-DKS_ENABLE_FS=1",
    "-DKS_ENABLE_PROC_CREATE=1",
    "-DKS_ENABLE_EXEC=1",
    "-DKS_ENABLE_NET=1",
    "-DKS_PROVIDE_STRING=1",
]


def compiler() -> str:
    return os.environ.get("CC", "gcc")


def aarch64_compiler() -> str:
    return os.environ.get("AARCH64_CC", "aarch64-linux-gnu-gcc")


AARCH64_COMPILE_FLAGS = [
    "-std=gnu11",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-tree-loop-distribute-patterns",
    "-fno-stack-protector",
    "-fno-common",
    "-fno-pic",
    "-fno-pie",
    "-nostdinc",
    "-DKS_ENABLE_FS=1",
    "-DKS_ENABLE_PROC_CREATE=1",
    "-DKS_ENABLE_EXEC=1",
    "-DKS_ENABLE_NET=1",
    "-DKS_PROVIDE_STRING=1",
]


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
            "single-header check: build/single-header/ks.h is missing; "
            "run 'make single-header' first",
            file=sys.stderr,
        )
        return 1

    with tempfile.TemporaryDirectory(prefix="ks-single-header-") as tmp:
        tmp_path = Path(tmp)
        include = f"-I{HEADER.parent}"
        ktypes = f"-I{KTYPES_INCLUDE}"
        kproc = f"-I{KPROC_INCLUDE}"

        objects: list[Path] = []
        for source in ("impl.c", "entry.c", "decl_probe.c"):
            obj = tmp_path / f"{source}.o"
            run(
                [
                    compiler(),
                    *COMPILE_FLAGS,
                    include,
                    ktypes,
                    kproc,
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

        # Advanced mode: the host provides arch/trap_frame_t; ktypes is still required.
        host_shim_obj = tmp_path / "host_shim_probe.o"
        run(
            [
                compiler(),
                *COMPILE_FLAGS,
                include,
                ktypes,
                kproc,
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

    check_aarch64(include, ktypes, kproc)
    print(f"single-header check: OK ({HEADER.relative_to(ROOT)})")
    return 0


def check_aarch64(include: str, ktypes: str, kproc: str) -> None:
    cc = aarch64_compiler()
    if shutil.which(cc) is None:
        print(f"aarch64 single-header check: SKIP ({cc} not found)")
        return

    with tempfile.TemporaryDirectory(prefix="ks-single-header-aarch64-") as tmp:
        tmp_path = Path(tmp)
        for source in ("aarch64_impl.c", "aarch64_decl_probe.c",
                       "aarch64_host_shim_probe.c"):
            run(
                [
                    cc,
                    *AARCH64_COMPILE_FLAGS,
                    include,
                    ktypes,
                    kproc,
                    "-c",
                    str(CHECK_DIR / source),
                    "-o",
                    str(tmp_path / f"{source}.o"),
                ]
            )
    print("aarch64 single-header check: OK")


if __name__ == "__main__":
    sys.exit(main())
