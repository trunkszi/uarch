"""Report the tools that the qualification suites need on this host."""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import ledger

sys.path.insert(0, str(ledger.REPOSITORY / "scripts"))
from cli.toolchains import COMPILERS

# Every suite builds with these, whatever its specification lists.
BUILD_TOOLS = {"cmake": r"^cmake version ([4-9]|\d\d)\.", "ninja": r"^\d"}
# The report covers these, but no suite needs them.
OPTIONAL_TOOLS = {"clang-musl": r"^clang version 21\.", "gcc-musl": r"\) 16\.2\."}
# Locations outside PATH, below / so that tests can replace the root.
FALLBACKS = {
    # Distributions install a perf wrapper that fails if no build matches the kernel.
    "perf": ("usr/lib/linux-tools-*/perf",),
    "gem5.opt": ("opt/gem5/build/*/gem5.opt", "opt/gem5/bin/gem5.opt"),
    "AMDuProfCLI": ("opt/AMDuProf*/bin/AMDuProfCLI",),
    "AMDuProfPcm": ("opt/AMDuProf*/bin/AMDuProfPcm",),
    "clang-tidy-23": ("opt/clang-tidy-23*/clang-tidy-23", "usr/lib/llvm-23/bin/clang-tidy"),
}
VERSION_FLAGS = {"gem5.opt": "-B"}


class Unavailable(Exception):
    """A tool is missing or unusable."""


def _run(*argv, timeout=30, **options):
    try:
        done = subprocess.run([str(part) for part in argv], env=ledger.clean_env({"LC_ALL": "C"}),
                              stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              errors="replace", timeout=timeout, check=False, **options)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise Unavailable(str(error)) from error
    if done.returncode:
        raise Unavailable(done.stdout.strip()[-300:] or f"{argv[0]} exited with {done.returncode}")
    return done.stdout.strip()


def _toolchain_root():
    # The CMake toolchain files read the same variable.
    return Path(os.environ.get("TOOLCHAIN_ROOT") or Path.home() / ".local/toolchain")


def _candidates(name, root):
    if name in COMPILERS:
        return [_toolchain_root() / name / COMPILERS[name]]
    paths = [shutil.which(name)]
    if name.startswith("llvm-"):
        # The LLVM tools must read the bitcode and objects of the compiler, so its own copies come first.
        paths.insert(0, _toolchain_root() / "clang-glibc/bin" / name)
    for pattern in FALLBACKS.get(name, ()):
        paths += sorted(Path(root).glob(pattern), reverse=True)
    return [Path(path) for path in paths if path]


def find_tool(name, pattern="", root="/"):
    """Return the path and version line of the first candidate that runs and matches the pattern."""
    reasons = []
    for path in _candidates(name, root):
        if not path.is_file():
            continue
        try:
            text = _run(path, VERSION_FLAGS.get(name, "--version"))
        except Unavailable as error:
            reasons.append(f"{path}: {error}")
            continue
        match = re.search(pattern, text, re.MULTILINE)
        if match:
            return path, text[text.rfind("\n", 0, match.start()) + 1:].partition("\n")[0].strip()
        reasons.append(f"{path}: the version does not match {pattern}")
    raise Unavailable("; ".join(reasons) or "not found")


def _find_c2c():
    """Return perf and its version if it can record cache line sharing on this CPU."""
    path, version = find_tool("perf", "^perf version")
    with tempfile.TemporaryDirectory() as scratch:
        _run(path, "c2c", "record", "-o", Path(scratch) / "perf.data", "--", "true")
    return path, version


def find_reference():
    """Return the uarch-rs checkout and the pinned commit that the parity suite compares with."""
    commit = ledger.check_specs()["gem5_o3_and_parity"]["parameters"]["reference_commit"]
    if configured := os.environ.get("UARCH_RS_DIR"):
        candidates = [Path(configured)]
    else:
        # A linked worktree is rarely next to the reference, but the main checkout is.
        common = _run("git", "-C", ledger.REPOSITORY, "rev-parse", "--path-format=absolute", "--git-common-dir")
        candidates = [Path(common).parent.with_name("uarch-rs"), ledger.REPOSITORY.with_name("uarch-rs")]
    for path in candidates:
        if (path / ".git").exists():
            _run("git", "-C", path, "cat-file", "-e", f"{commit}^{{commit}}")
            return path, commit
    raise Unavailable("no checkout found, set UARCH_RS_DIR")


def system_headers():
    root = Path("/usr/include/c++/v1")
    for name in ("__config", "span", "array", "string_view"):
        if not (root / name).is_file():
            raise Unavailable(f"missing libc++ header {root / name}")
    return root, root.name


def inspect(suites):
    """Probe every tool of the suites. The report lists all gaps instead of stopping at the first."""
    specs = ledger.check_specs()
    required = dict(BUILD_TOOLS)
    for suite in suites:
        required |= specs[suite]["tools"]
    special = {"libc++-headers": system_headers, "perf c2c": _find_c2c, "uarch-rs": find_reference}
    report = {"tools": {}, "errors": []}
    for name, pattern in sorted({**OPTIONAL_TOOLS, **required}.items()):
        entry = {"required": name in required, "path": None, "version": None, "error": None}
        try:
            path, entry["version"] = special[name]() if name in special else find_tool(name, pattern)
            entry["path"] = str(path)
        except Unavailable as error:
            entry["error"] = str(error)
            if entry["required"]:
                report["errors"].append(f"{name}: {error}")
        report["tools"][name] = entry
    report["ready"] = not report["errors"]
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="inspect the host without changing it (default)")
    parser.add_argument("--suite", choices=("all", *ledger.SUITES), default="all")
    parser.add_argument("--json", action="store_true", help="print the report as JSON")
    args = parser.parse_args(argv)
    try:
        report = inspect(ledger.SUITES if args.suite == "all" else (args.suite,))
    except ledger.SpecError as error:
        report = {"tools": {}, "errors": [str(error)], "ready": False}
    if args.json:
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        for name, entry in report["tools"].items():
            print(f"{name}: {entry['version'] or entry['error']}")
        print("\n".join(report["errors"]) or "All required tools are available.")
    return 0 if report["ready"] else 2


if __name__ == "__main__":
    sys.exit(main())
