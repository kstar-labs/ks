#!/usr/bin/env python3
"""Generate the STB-style single-header distribution of ks.

The modular sources under include/ and src/ remain the source of truth.
This tool merges the active host-backed library headers, implementation
headers and the ten host-mode source files into one file guarded by
KS_IMPLEMENTATION. The generated header carries x86_64 and AArch64 ABI
shims guarded by their ARCH_* macros; native modules are intentionally not
included.
"""
from __future__ import annotations

import argparse
import heapq
import os
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path
from typing import Optional

ROOT = Path(__file__).resolve().parent.parent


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
DEFAULT_OUTPUT = ROOT / "build" / "single-header" / "ks.h"
VERSION_FILE = ROOT / "VERSION"
LICENSE_FILE = ROOT / "LICENSE"
PRELUDE_FILE = ROOT / "tools" / "stb_prelude.h"
OUTER_GUARD = "KS_SINGLE_HEADER_H"
PUBLIC_ROOT = "include/ks.h"

SOURCES = [
    "src/syscall.c",
    "src/syscall_trace.c",
    "src/ks_host_memory.c",
    "src/ks_host_system.c",
    "src/ks_host_task.c",
    "src/ks_host_core.c",
    "src/ks_host_log.c",
    "src/ks_host_fs.c",
    "src/ks_host_net.c",
    "src/pmap_compat.c",
]

INCLUDE_ROOTS = [
    ROOT / "include",
    ROOT / "src",
]

# These are supplied by the single-header prelude, not merged from the host tree.
HOST_SHIM_NAMES = {
    "ktypes.h",
    "arch.h",
    "exception.h",
    "arch/x86_64/exception.h",
    "arch/aarch64/exception.h",
    "arch/riscv64/exception.h",
    "trap.h",
    "string.h",
}

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+([<"])([^>"]+)[>"]')
ANY_INCLUDE_RE = re.compile(r"^\s*#\s*include\b")
DEFINE_RE = re.compile(r"^\s*#\s*define\s+([A-Za-z_]\w*)")
STATIC_FUNC_RE = re.compile(
    r"^\s*static\s+(?:inline\s+)?(?:const\s+)?[A-Za-z_][\w\s\*]*?\b"
    r"([A-Za-z_]\w*)\s*\(",
    re.MULTILINE,
)
STATIC_VAR_RE = re.compile(
    r"^\s*static\s+(?:const\s+)?(?!inline\b)[A-Za-z_][\w\s\*]*?\b"
    r"([A-Za-z_]\w*)\s*(?:\[|=|;)",
    re.MULTILINE,
)


class AmalgamateError(Exception):
    pass


def rel(path: Path) -> str:
    return path.relative_to(ROOT).as_posix()


def display_path(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path)


def read_version() -> tuple[int, int, int, str]:
    try:
        text = VERSION_FILE.read_text(encoding="utf-8").strip()
    except OSError as error:
        raise AmalgamateError(f"cannot read VERSION: {error}") from error
    match = re.match(r"^([0-9]+)\.([0-9]+)\.([0-9]+)(.*)$", text)
    if not match:
        raise AmalgamateError(f"invalid VERSION {text!r}; expected MAJOR.MINOR.PATCH")
    return int(match.group(1)), int(match.group(2)), int(match.group(3)), text


def discover_headers() -> set[str]:
    """Ask the C preprocessor which headers the host-mode sources include."""
    cc = os.environ.get("CC", "gcc")
    cmd = [
        cc,
        "-std=gnu11",
        "-E",
        "-M",
        "-nostdinc",
        f"-I{ROOT / 'tests' / 'fake_host' / 'include'}",
        f"-I{ktypes_include()}",
        f"-I{kproc_include()}",
        f"-I{ROOT / 'include'}",
        f"-I{ROOT / 'src'}",
        "-DARCH_X86_64=1",
        "-DARCH_AARCH64=0",
        "-DARCH_RISCV64=0",
        "-DKS_ENABLE_FS=1",
        "-DKS_ENABLE_PROC_CREATE=1",
        "-DKS_ENABLE_EXEC=1",
        "-DKS_ENABLE_NET=1",
        *SOURCES,
    ]
    result = subprocess.run(cmd, cwd=ROOT, text=True, capture_output=True)
    if result.returncode != 0:
        raise AmalgamateError(
            "header discovery failed:\n"
            + " ".join(cmd)
            + "\n"
            + result.stderr
        )
    text = result.stdout.replace("\\\n", " ")
    if ":" not in text:
        raise AmalgamateError("unexpected preprocessor dependency output")
    deps = text.split(":", 1)[1]
    headers: set[str] = set()
    for token in deps.split():
        p = Path(token)
        if not p.is_absolute():
            p = ROOT / p
        p = p.resolve()
        try:
            path = p.relative_to(ROOT)
        except ValueError:
            continue
        if path.parts[0] not in ("include", "src") or p.suffix != ".h":
            continue
        headers.add(path.as_posix())
    if PUBLIC_ROOT not in headers:
        headers.add(PUBLIC_ROOT)
    return headers


def resolve_include(current_rel: str, target: str, allowed: set[str]) -> Optional[Path]:
    """Resolve an include to an allowed library header, or return None."""
    if target in HOST_SHIM_NAMES:
        return None
    current = ROOT / current_rel
    candidates = [current.parent / target]
    candidates.extend(root / target for root in INCLUDE_ROOTS)
    for candidate in candidates:
        try:
            candidate = candidate.resolve()
            path = candidate.relative_to(ROOT).as_posix()
        except (OSError, ValueError):
            continue
        if path in allowed:
            return candidate
    return None


def parse_includes(path_rel: str, allowed: set[str]) -> list[Path]:
    dependencies: list[Path] = []
    for line_no, line in enumerate(
        (ROOT / path_rel).read_text(encoding="utf-8").splitlines(), 1
    ):
        match = INCLUDE_RE.match(line)
        if not match:
            if ANY_INCLUDE_RE.match(line):
                raise AmalgamateError(f"{path_rel}:{line_no}: unsupported include form")
            continue
        delimiter, target = match.group(1), match.group(2)
        if delimiter != '"':
            # Host-mode sources only have angle includes in native branches.
            continue
        resolved = resolve_include(path_rel, target, allowed)
        if resolved is not None:
            dependencies.append(resolved)
    return dependencies


def topo_sort(files: set[str], dependencies: dict[str, list[Path]], root: Path) -> list[str]:
    names = {path: Path(path) for path in files}
    indegree = {name: 0 for name in names}
    dependents: dict[str, list[str]] = {name: [] for name in names}
    by_path = {str(p.resolve()): name for name, p in names.items()}

    for name, path in names.items():
        for dependency in sorted(set(dependencies.get(name, []))):
            dep_name = by_path.get(str(dependency.resolve()))
            if dep_name is None:
                continue
            dependents[dep_name].append(name)
            indegree[name] += 1

    ready = [name for name, degree in indegree.items() if degree == 0]
    heapq.heapify(ready)
    result: list[str] = []
    while ready:
        name = heapq.heappop(ready)
        result.append(name)
        for dependent in sorted(dependents[name]):
            indegree[dependent] -= 1
            if indegree[dependent] == 0:
                heapq.heappush(ready, dependent)

    if len(result) != len(files):
        cycle = ", ".join(sorted(name for name, degree in indegree.items() if degree))
        raise AmalgamateError(f"include dependency cycle among: {cycle}")
    return result


def strip_includes(path_rel: str) -> str:
    lines: list[str] = []
    for line_no, line in enumerate(
        (ROOT / path_rel).read_text(encoding="utf-8").splitlines(), 1
    ):
        if INCLUDE_RE.match(line):
            continue
        if ANY_INCLUDE_RE.match(line):
            raise AmalgamateError(f"{path_rel}:{line_no}: unsupported include form")
        lines.append(line)
    return "\n".join(lines).rstrip() + "\n"


def section(title: str, path_rel: str) -> str:
    return (
        "\n"
        "/* ============================================================================\n"
        f" * {title}: {path_rel}\n"
        " * ========================================================================== */\n"
    )


def source_macros(path_rel: str) -> list[str]:
    names = set()
    for line in (ROOT / path_rel).read_text(encoding="utf-8").splitlines():
        match = DEFINE_RE.match(line)
        if match:
            names.add(match.group(1))
    return sorted(names)


def source_text(path_rel: str) -> str:
    text = strip_includes(path_rel)
    macros = source_macros(path_rel)
    if macros:
        lines = ["\n/* End of source-local macros. */"]
        lines.extend(f"#undef {name}" for name in macros)
        lines.append("")
        text += "\n".join(lines)
    return text


def architecture_owner(path_rel: str) -> Optional[str]:
    """Return the exclusive architecture for include/arch/<arch>/... files."""
    parts = Path(path_rel).parts
    if len(parts) >= 3 and parts[0] == "include" and parts[1] == "arch":
        return parts[2]
    return None


def static_collisions(files: list[str]) -> dict[str, list[str]]:
    owners: dict[str, list[str]] = defaultdict(list)
    for path_rel in files:
        text = (ROOT / path_rel).read_text(encoding="utf-8")
        names = set(STATIC_FUNC_RE.findall(text)) | set(STATIC_VAR_RE.findall(text))
        for name in names:
            owners[name].append(path_rel)

    collisions: dict[str, list[str]] = {}
    for name, paths in owners.items():
        unique_paths = sorted(set(paths))
        conflict = False
        for index, left in enumerate(unique_paths):
            left_arch = architecture_owner(left)
            for right in unique_paths[index + 1:]:
                right_arch = architecture_owner(right)
                if (left_arch is not None and right_arch is not None and
                        left_arch != right_arch):
                    continue
                conflict = True
                break
            if conflict:
                break
        if conflict:
            collisions[name] = unique_paths
    return collisions


def preamble(version: str) -> str:
    try:
        license_text = LICENSE_FILE.read_text(encoding="utf-8").rstrip()
    except OSError as error:
        raise AmalgamateError(f"cannot read LICENSE: {error}") from error
    lines = [
        "/*",
        f" * ks single-header distribution, version {version}",
        " *",
        " * Generated by tools/amalgamate.py from include/ and src/.",
        " * Do not edit this file directly; edit the modular sources and run",
        " * `make single-header`.",
        " *",
        " * STB-style usage:",
        " *   In exactly one C translation unit:",
        " *     #define KS_IMPLEMENTATION",
        " *     #include \"ks.h\"",
        " *   In every other translation unit:",
        " *     #include \"ks.h\"",
        " *",
        " * This header depends on ktypes.h for base types and kproc.h for the",
        " * Linux per-process state types; put both include directories on the",
        " * compiler search path.",
        " *",
        " * This host-backed header supports x86_64 and AArch64. The host supplies",
        " * the host ops in ks_host.h and typically calls ks_handler(trap_frame_t *)",
        " * from its syscall entry. The default prelude selects the architecture",
        " * from the compiler and provides the matching trap_frame_t; define",
        " * KS_HOST_SHIM to supply your own architecture headers, NUM_REGS and",
        " * trap_frame_t.",
        " *",
        " * No libc is required if the host provides memcpy/memset/strlen, or if",
        " * KS_PROVIDE_STRING is set to 1 in the implementation unit.",
        " *",
        " * License:",
        " *",
    ]
    if license_text:
        for line in license_text.splitlines():
            lines.append(" * " + line.replace("*/", "* /") if line else " *")
    else:
        lines.append(" * (see LICENSE)")
    lines.append(" */")
    return "\n".join(lines)


def generate() -> tuple[str, int, int, int]:
    major, minor, patch, version = read_version()
    allowed = discover_headers()
    header_deps = {
        path: parse_includes(path, allowed) for path in allowed
    }
    for source in SOURCES:
        parse_includes(source, allowed)

    # Everything reachable from the public umbrella is public. The umbrella
    # itself is replaced by the generated preamble.
    public: set[str] = set()
    work = [PUBLIC_ROOT]
    while work:
        path = work.pop()
        if path in public:
            continue
        public.add(path)
        for dependency in header_deps.get(path, []):
            dep_rel = rel(dependency)
            if dep_rel not in public:
                work.append(dep_rel)

    config = "src/ks_config.h"
    if config not in public:
        raise AmalgamateError("public header set does not include ks_config.h")

    public_emit = {p for p in public if p not in (PUBLIC_ROOT, config)}
    public_order = topo_sort(public_emit, header_deps, ROOT)
    implementation = allowed - public
    implementation_order = topo_sort(implementation, header_deps, ROOT)

    collisions = static_collisions(
        sorted(public_emit)
        + implementation_order
        + SOURCES
    )
    if collisions:
        details = "; ".join(
            f"{name}: {', '.join(paths)}"
            for name, paths in sorted(collisions.items())
        )
        raise AmalgamateError(f"static symbol collisions across files: {details}")

    prelude = PRELUDE_FILE.read_text(encoding="utf-8").rstrip() + "\n"

    parts = [preamble(version)]
    parts.append(f"#ifndef {OUTER_GUARD}")
    parts.append(f"#define {OUTER_GUARD}")
    parts.append("")
    parts.append("#define KS_STB 1")
    parts.append(f"#define KS_VERSION_MAJOR {major}")
    parts.append(f"#define KS_VERSION_MINOR {minor}")
    parts.append(f"#define KS_VERSION_PATCH {patch}")
    parts.append(f"#define KS_VERSION_STRING \"{version}\"")
    parts.append("")
    parts.append("/* ============================================================================\n"
                 " * portability prelude\n"
                 " * ========================================================================== */")
    parts.append(prelude)

    parts.append(section("public configuration", config))
    parts.append(strip_includes(config))

    for path in public_order:
        parts.append(section("public declarations", path))
        parts.append(strip_includes(path))

    parts.append("\n#ifdef KS_IMPLEMENTATION\n")
    parts.append("/* Implementation section: exactly one translation unit. */\n")
    for path in implementation_order:
        parts.append(section("implementation helper", path))
        parts.append(strip_includes(path))
    for path in SOURCES:
        parts.append(section("implementation source", path))
        parts.append(source_text(path))

    parts.append(
        "\n#if KS_PROVIDE_STRING\n"
        "/* Optional freestanding string runtime (KS_PROVIDE_STRING=1). */\n"
        "void *memcpy(void *dst, const void *src, size_t count)\n"
        "{\n"
        "    unsigned char *d = (unsigned char *)dst;\n"
        "    const unsigned char *s = (const unsigned char *)src;\n"
        "    while (count-- != 0U)\n"
        "        *d++ = *s++;\n"
        "    return dst;\n"
        "}\n\n"
        "void *memset(void *dst, int value, size_t count)\n"
        "{\n"
        "    unsigned char *d = (unsigned char *)dst;\n"
        "    unsigned char c = (unsigned char)value;\n"
        "    while (count-- != 0U)\n"
        "        *d++ = c;\n"
        "    return dst;\n"
        "}\n\n"
        "size_t strlen(const char *s)\n"
        "{\n"
        "    size_t n = 0U;\n"
        "    while (s[n] != '\\0')\n"
        "        n++;\n"
        "    return n;\n"
        "}\n"
        "#endif /* KS_PROVIDE_STRING */\n"
        "\n#endif /* KS_IMPLEMENTATION */\n"
    )
    parts.append(f"#endif /* {OUTER_GUARD} */\n")

    text = "\n".join(parts)
    for line in text.splitlines():
        if not ANY_INCLUDE_RE.match(line):
            continue
        match = INCLUDE_RE.match(line)
        if (match is None or match.group(1) != '"' or
                match.group(2) not in {"ktypes.h", "kproc.h"}):
            raise AmalgamateError(
                "generated header still contains an unexpected active #include"
            )
    return text, len(public_emit), len(implementation), len(SOURCES)


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--output",
        type=Path,
        default=DEFAULT_OUTPUT,
        help=f"output path (default: {DEFAULT_OUTPUT.relative_to(ROOT)})",
    )
    args = parser.parse_args(argv)
    output = args.output
    if not output.is_absolute():
        output = ROOT / output
    try:
        text, public_count, internal_count, source_count = generate()
        major, minor, patch, version = read_version()
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(text, encoding="utf-8")
    except (AmalgamateError, OSError) as error:
        print(f"single header: FAILED: {error}", file=sys.stderr)
        return 1
    print(
        f"single header: OK (version {version}, {public_count} public headers, "
        f"{internal_count} private headers, {source_count} sources -> {display_path(output)})"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
