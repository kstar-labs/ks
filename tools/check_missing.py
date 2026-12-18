#!/usr/bin/env python3
"""Report headers referenced by the vendored Linux ABI module that are absent."""
from pathlib import Path
import argparse
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
VENDOR = ROOT / "vendor" / "avatar-next"
CONFIG = VENDOR / "kernel" / "linux" / "syscall_lab_config.h"
INCLUDE_RE = re.compile(r"^\s*#\s*include\s*([<\"])([^>\"]+)[>\"]")
DEFINE_RE = re.compile(r"^\s*#\s*define\s+(SYSCALL_LAB_ENABLE_\w+)\s+(\d+)")

ARCHES = ("x86_64", "aarch64", "riscv64")

# A disabled subsystem also disables implementation directories that belong to
# that subsystem. The header stays in the vendor tree; active files that still
# include it are reported as "disabled" dependencies, not as missing headers.
DISABLED_PREFIXES = {
    "SYSCALL_LAB_ENABLE_NATIVE_TASK": (("kernel", "linux", "core"),),
    "SYSCALL_LAB_ENABLE_NATIVE_FS": (("kernel", "linux", "fs"), ("kernel", "linux", "io")),
    "SYSCALL_LAB_ENABLE_MM": (("kernel", "linux", "mm", "brk.c"),
                              ("kernel", "linux", "mm", "mmap.c")),
    "SYSCALL_LAB_ENABLE_NET": (("kernel", "linux", "net"),),
    "SYSCALL_LAB_ENABLE_EXEC": (("kernel", "linux", "exec"), ("include", "linux", "exec.h")),
}


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arch", choices=ARCHES, default="x86_64",
                        help="select the target architecture (default: x86_64)")
    parser.add_argument("--host-include", action="append", default=[], metavar="DIR",
                        help="host header search directory (repeatable)")
    return parser.parse_args()


def read_flags() -> dict[str, int]:
    flags = {}
    for line in CONFIG.read_text().splitlines():
        match = DEFINE_RE.match(line)
        if match:
            flags[match.group(1)] = int(match.group(2))
    return flags


def main() -> int:
    args = parse_args()
    flags = read_flags()

    conditions = dict(flags)
    for arch in ARCHES:
        conditions[f"ARCH_{arch.upper()}"] = 1 if arch == args.arch else 0

    disabled_prefixes = set()
    for flag, prefixes in DISABLED_PREFIXES.items():
        if flags.get(flag, 0) == 0:
            disabled_prefixes.update(prefixes)

    # The audit is target-specific. AArch64 headers are not dependencies of an
    # x86_64 build, and the x86_64 assembly entry is not part of a non-x86 build.
    for arch in ARCHES:
        if arch != args.arch:
            disabled_prefixes.add(("include", "arch", arch))
    if args.arch != "x86_64":
        disabled_prefixes.add(("boot", "x86_64"))

    host_includes: list[Path] = []
    for value in args.host_include:
        p = Path(value)
        if not p.is_absolute():
            p = ROOT / p
        host_includes.append(p.resolve())

    all_files = sorted(
        p for p in VENDOR.rglob("*")
        if p.suffix in {".c", ".h", ".S"}
    )

    def disabled(path: Path) -> bool:
        rel = path.relative_to(VENDOR).parts
        return any(rel[:len(prefix)] == prefix for prefix in disabled_prefixes)

    active = [p for p in all_files if not disabled(p)]
    skipped = len(all_files) - len(active)
    missing: dict[str, set[str]] = {}
    hidden: dict[str, set[str]] = {}
    resolved: set[str] = set()
    host_resolved: set[str] = set()

    conditionless = re.compile(r"^\s*#\s*(if|ifdef|ifndef|else|elif|endif)\b(.*)$")
    token_re = re.compile(r"\s*(&&|\|\||!|\(|\)|[0-9]+|[A-Za-z_]\w*)")

    def condition_value(expr: str):
        """Evaluate known feature/arch expressions; None if unknown.

        Supports feature/arch identifiers, `!`, `&&`, `||`, parentheses and
        integer constants. Other identifiers leave the result unknown, so both
        branches are scanned conservatively.
        """
        expr = expr.strip()
        tokens = []
        pos = 0
        while pos < len(expr):
            match = token_re.match(expr, pos)
            if not match:
                if expr[pos:].strip() == "":
                    break
                return None
            tokens.append(match.group(1))
            pos = match.end()
        if not tokens:
            return None
        index = 0

        def parse_primary():
            nonlocal index
            if index >= len(tokens):
                raise ValueError
            token = tokens[index]
            index += 1
            if token == "!":
                return not parse_primary()
            if token == "(":
                value = parse_or()
                if index >= len(tokens) or tokens[index] != ")":
                    raise ValueError
                index += 1
                return value
            if token in ("0", "1"):
                return token == "1"
            if token in conditions:
                return bool(conditions[token])
            raise ValueError

        def parse_and():
            nonlocal index
            value = parse_primary()
            while index < len(tokens) and tokens[index] == "&&":
                index += 1
                rhs = parse_primary()
                value = value and rhs
            return value

        def parse_or():
            nonlocal index
            value = parse_and()
            while index < len(tokens) and tokens[index] == "||":
                index += 1
                rhs = parse_and()
                value = value or rhs
            return value

        try:
            value = parse_or()
        except ValueError:
            return None
        if index != len(tokens):
            return None
        return value

    def source_includes(text: str):
        # Simple preprocessor model: evaluate known feature/arch conditions,
        # handle #elif chains, and scan unknown conditions conservatively.
        stack = []  # known, parent, taken, active
        for line in text.splitlines():
            directive = conditionless.match(line)
            if directive:
                kind, arg = directive.group(1), directive.group(2).strip()
                parent = stack[-1]["active"] if stack else True
                if kind == "if":
                    value = condition_value(arg)
                    if value is None:
                        stack.append({"known": False, "parent": parent,
                                      "taken": True, "active": parent})
                    else:
                        stack.append({"known": True, "parent": parent,
                                      "taken": value, "active": parent and value})
                elif kind in ("ifdef", "ifndef"):
                    value = bool(conditions.get(arg, 0)) if arg in conditions else None
                    if value is None:
                        stack.append({"known": False, "parent": parent,
                                      "taken": True, "active": parent})
                    else:
                        if kind == "ifndef":
                            value = not value
                        stack.append({"known": True, "parent": parent,
                                      "taken": value, "active": parent and value})
                elif kind == "elif":
                    if stack:
                        frame = stack[-1]
                        if not frame["known"]:
                            frame["active"] = frame["parent"]
                        elif frame["taken"]:
                            frame["active"] = False
                        else:
                            value = condition_value(arg)
                            if value is None:
                                frame["known"] = False
                                frame["active"] = frame["parent"]
                            else:
                                frame["taken"] = value
                                frame["active"] = frame["parent"] and value
                elif kind == "else":
                    if stack:
                        frame = stack[-1]
                        if not frame["known"]:
                            frame["active"] = frame["parent"]
                        elif frame["taken"]:
                            frame["active"] = False
                        else:
                            frame["taken"] = True
                            frame["active"] = frame["parent"]
                elif kind == "endif":
                    if stack:
                        stack.pop()
                continue
            active_line = stack[-1]["active"] if stack else True
            if not active_line:
                continue
            match = INCLUDE_RE.match(line)
            if match:
                yield match.group(2)

    for source in active:
        try:
            text = source.read_text(errors="ignore")
        except OSError:
            continue
        for header in source_includes(text):
            candidates = [source.parent / header]
            candidates.extend(h / header for h in host_includes)
            candidates.append(VENDOR / "include" / header)
            candidates.append(VENDOR / "kernel" / header)
            found = next((c for c in candidates if c.exists()), None)
            if found is not None:
                try:
                    found.relative_to(VENDOR)
                except ValueError:
                    host_resolved.add(header)
                    resolved.add(header)
                    continue
                if disabled(found):
                    hidden.setdefault(header, set()).add(str(source.relative_to(VENDOR)))
                else:
                    resolved.add(header)
                continue
            missing.setdefault(header, set()).add(str(source.relative_to(VENDOR)))

    print(f"module flags: {flags}")
    print("arch: " + " ".join(
        f"ARCH_{arch.upper()}={conditions[f'ARCH_{arch.upper()}']}" for arch in ARCHES))
    print("host include dirs: " + (", ".join(str(p) for p in host_includes) or "(none)"))
    print(f"active source files: {len(active)} (excluded by flags/arch: {skipped})")
    print(f"resolved include paths: {len(resolved)}")
    print(f"host-resolved include paths: {len(host_resolved)}")
    print(f"missing include paths: {len(missing)}")
    print(f"headers behind disabled modules: {len(hidden)}\n")

    def dump(title: str, entries: dict[str, set[str]]) -> None:
        print(title)
        for header in sorted(entries):
            users = sorted(entries[header])
            shown = ", ".join(users[:4])
            if len(users) > 4:
                shown += f" (+{len(users) - 4} more)"
            print(f"  {header}: {shown}")
        print()

    dump("MISSING (not found in vendor or host include paths):", missing)
    dump("DISABLED MODULE DEPENDENCIES (still referenced by active files):", hidden)
    return 0


if __name__ == "__main__":
    sys.exit(main())
