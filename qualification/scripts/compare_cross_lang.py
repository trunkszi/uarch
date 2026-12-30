"""Compare measured probe costs. The two pinned guests retain their own input streams."""
import argparse
import json
import math
import re
import subprocess
import sys
from pathlib import Path

import ledger
import prepare_host
from run_coherence_c2c_tma import quiet_core
from run_gem5_o3_and_parity import SUITE, checksum, output, simulate

UNSUPPORTED = "unsupported_in_pinned_reference"


def rust_build(root, commit):
    if output("git", "rev-parse", "HEAD", cwd=root).strip() != commit or output("git", "status", "--porcelain", cwd=root):
        raise ValueError("reference must be clean and pinned")
    build = ledger.ROOT / "build/reference"
    env = ledger.build_env(build)
    target = "x86_64-unknown-linux-gnu"
    env.update(CARGO_PROFILE_RELEASE_LTO="off", CARGO_ENCODED_RUSTFLAGS="-Ctarget-cpu=x86-64",
               CARGO_BUILD_JOBS=ledger.BUILD_JOBS)
    messages = output("cargo", "rustc", "--locked", "-p", "uarch-probes", "--release", "--lib",
                      "--message-format=json", "--target", target, "--target-dir", build, "--",
                      "--emit=llvm-ir,asm,obj,link", env=env, cwd=root)
    archive, = [Path(f) for m in map(json.loads, messages.splitlines()) if m.get("target", {}).get("name") == "uarch_probes"
                for f in m["filenames"] if f.endswith(".rlib")]
    # Compile the reference's own embedded guest unchanged, without invoking its unbounded thread pool.
    code = (root / "xtask/src/codegen.rs").read_text().split('const GEM5_GUEST: &str = r#"', 1)[1].split('"#;', 1)[0]
    guest = build / "guest"
    cmd = ["rustc", "--edition=2024", "-O", "-Ctarget-cpu=x86-64", "-Cpanic=abort", "-Crelocation-model=static",
           "-Clink-arg=-nostdlib", "-Clink-arg=-static", "-Clink-arg=-Wl,--no-dynamic-linker",
           "--extern", f"uarch_probes={archive}", "-L", f"dependency={archive.parent}",
           "-L", f"dependency={build}/release/deps", "-o", guest, "-"]
    for path in sorted({p.parent for p in build.rglob("*") if p.suffix in (".rlib", ".so", ".rmeta")}):
        cmd.extend(["-L", f"dependency={path}"])
    if archive.with_suffix(".rmeta").exists():
        cmd.extend(["--extern", f"uarch_probes={archive.with_suffix('.rmeta')}"])
    output(*cmd, input=code, cwd=root, env=env)
    return guest, archive


def disassemble(objects, names):
    tool = prepare_host.find_tool("llvm-objdump")[0]
    found = {}
    for obj in objects:
        current = None
        for line in output(tool, "-d", "--no-show-raw-insn", obj).splitlines():
            if header := re.match(r"^[0-9a-f]+ <([^>]+)>:", line):
                current = header[1]
                if current in names:
                    if current in found:
                        raise ValueError(f"duplicate symbol {current}")
                    found[current] = []
            elif current in names and (ins := re.match(r"\s*[0-9a-f]+:\s+(.+)", line)):
                asm = ins[1].split("#")[0].strip()
                # MCA only needs the instruction form, not an ELF branch destination.
                asm = re.sub(r"^(j\w+|callq?)\s+0x\w+.*", r"\1 .Lexit", asm)
                found[current].append(asm)
    # Early returns can precede a second path in the same ELF symbol.
    for instructions in found.values():
        while instructions and re.match(r"^(?:data16\s+|cs\s+)*nop", instructions[-1]):
            instructions.pop()
    return found


def static_metrics(objects, names):
    functions = disassemble(objects, names)
    tool = prepare_host.find_tool("llvm-mca")[0]
    result = {}
    for name in names:
        lines = functions[name]
        if not lines:
            raise ValueError(name)
        row = dict(instructions=len(lines), mca_rthroughput={})
        for cpu in ("znver4", "znver5"):
            report = output(tool, "-mcpu="+cpu, input="\n".join(lines+[".Lexit:", ""]), stderr=subprocess.PIPE)
            row["mca_rthroughput"][cpu] = float(re.search(r"Block RThroughput:\s+([\d.]+)", report)[1])
        result[name] = row
    return result


def native_cycles(guest, name, cpu, evidence):
    samples = []
    for n in (1000000, 5000000, 9000000):
        cmd = ["taskset", "-c", str(cpu), prepare_host.find_tool("perf")[0], "stat", "-x", ";", "-e", "cycles:u",
               "--", guest, "--probe", name, "--iterations", f"{n:010}"]
        run = subprocess.run(cmd, check=True, capture_output=True, text=True, timeout=30)
        checksum(run.stdout, name, n)
        value, _, _, _, active, *_ = next(line.split(";") for line in run.stderr.splitlines() if ";cycles" in line)
        if float(active) < 99:
            raise ValueError(run.stderr)
        samples.append(int(value))
    if not samples[0] < samples[1] < samples[2]:
        raise ValueError(samples)
    evidence[name] = samples
    return (samples[2]-samples[0])/8000000


def compare(params, cpp, rust, profiles):
    names = params["cross_language_probes"]
    shared = params["cross_language_shared_runtime_probes"]
    dims = params["cross_language_dimensions"]
    metrics = dict(pairs=len(names), shared_runtime_pairs=len(shared), dimensions=len(dims), missing=0, failed_pairs=0)
    rows = {}
    for name in names:
        row = {}
        failed = False
        for dim in dims:
            if name not in shared and dim in ("gem5_cycles_per_op", "pmu_cycles_per_op"):
                reason = "Absent from the pinned Rust Probe enum"
                if name.startswith("x86_v3"):
                    reason += " and outside the simulator BMI/VEX instruction subset"
                elif name == "fast_divisor_u64_rem":
                    reason = "Present in Rust but absent from the C++ executable baseline"
                row[dim] = dict(status=UNSUPPORTED, reason=reason)
                continue
            cells = {lang: table.get(name, {}).get(dim) for lang, table in (("cpp", cpp), ("rust", rust))}
            keys = {"mca_rthroughput": ["znver4", "znver5"], "gem5_cycles_per_op": profiles}.get(dim)
            for value in cells.values():
                values = [value] if keys is None else [value.get(k) if isinstance(value, dict) else None for k in keys]
                for number in values:
                    if number is None:
                        metrics["missing"] += 1
                    if type(number) not in (float, int) or not math.isfinite(number) or number <= 0:
                        failed = True
            row[dim] = cells
        metrics["failed_pairs"] += int(failed)
        rows[name] = row
    return dict(metrics=metrics, rows=rows, reference=params["reference_commit"])


def render(report):
    lines = ["# Probe comparison", "", "Each guest retains its own input distribution and loop overhead.",
             "Runtime cells outside the pinned intersection lack a guest implementation or BMI/VEX support.",
             "No relative speed threshold is specified. Both measurements must be finite and positive.", "",
             "| Probe | Metric | C++26 | Rust |", "|---|---|---|---|"]
    for name, row in report["rows"].items():
        for metric, pair in row.items():
            values = [json.dumps(pair.get(lang), sort_keys=True) if lang in pair else pair["status"] + " (" + pair["reason"] + ")" for lang in ("cpp", "rust")]
            lines.append(f"| {name} | {metric} | {values[0]} | {values[1]} |")
    return "\n".join(lines)+"\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("cpp", "rust", "out", "json-out"):
        parser.add_argument("--"+flag, type=Path, required=True)
    args = parser.parse_args()
    params = ledger.check_specs()[SUITE]["parameters"]
    table = json.loads(((args.cpp / "measurements.json") if args.cpp.is_dir() else args.cpp).read_text())
    mode = next(m for m, profiles in params["profiles"].items() if profiles.keys() == table.keys())
    shared = params["cross_language_shared_runtime_probes"]
    names = params["cross_language_probes"]
    with ledger.heavy_lock():
        guest, archive = rust_build(args.rust.resolve(), params["reference_commit"])
        reference = simulate(args.rust.resolve(), guest, args.out.resolve().parent / "rust", params, mode, shared)
        tree = ledger.build("clang-release", "uarch_qualification_probes")
        objects = (tree / "CMakeFiles/uarch_qualification_probes.dir").rglob("*.cc.o")
        cpp, rust = static_metrics(objects, names), static_metrics([archive], names)
        binary = ledger.REPOSITORY / "build/clang-glibc-release/src/tools/uarch_gem5_probe"
        pmu = dict(core=quiet_core(), iterations=[1000000, 5000000, 9000000], cpp={}, rust={})
        for name in shared:
            for data, measurements, exe in ((cpp, table, binary), (rust, reference, guest)):
                data[name]["gem5_cycles_per_op"] = {p: rows[name]["cycles"] for p, rows in measurements.items()}
                data[name]["pmu_cycles_per_op"] = native_cycles(exe, name, pmu["core"], pmu["cpp" if data is cpp else "rust"])
        report = compare(params, cpp, rust, list(table))
        report["pmu_cycles"] = pmu
        ledger.write_text(args.json_out, json.dumps(report, indent=2, allow_nan=False)+"\n")
        ledger.write_text(args.out, render(report))
        return int(bool(report["metrics"]["failed_pairs"] or report["metrics"]["missing"]))


if __name__ == "__main__":
    sys.exit(main())
