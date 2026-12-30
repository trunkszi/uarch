"""Measure the C++ O3 baseline and the pinned runtime intersection."""
import concurrent.futures
import json
import re
import subprocess
import sys
from pathlib import Path

import ledger
import prepare_host
from run_coherence_c2c_tma import cores, fit

SUITE = "gem5_o3_and_parity"
BASE = ("bitword_low_matches", "bitword_high_matches", "flow_select_register_u64", "flow_select_u64",
        "fast_divisor_u64_div", "fast_divisor_u32_rem", "uarch_arch_scalar_gather", "text_eq16",
        "bits_all_of3", "delegate_dispatch", "flow_select_register_cmp_u64", "fast_divisor_u64_div_branchless")
COUNTERS = ("numCycles", "idleCycles", "commitStats0.numOps", "rename.renamedInsts", "rename.status::Idle",
            "rename.status::Squashing", "commit.branchMispredicts", "iew.memOrderViolationEvents")


def output(*cmd, **kwargs):
    return subprocess.check_output(cmd, text=True, timeout=240, **kwargs)


def stats(text):
    data = {}
    for line in text.splitlines():
        words = line.split()
        if len(words) < 2:
            continue
        name = words[0].removeprefix("system.cpu.")
        if name in COUNTERS:
            if name in data or not words[1].isdigit():
                raise ValueError(line)
            data[name] = int(words[1])
    if data.keys() != set(COUNTERS):
        raise ValueError(f"missing counters {set(COUNTERS) - data.keys()}")
    return data


def checksum(text, probe, n):
    values = re.findall(r"UARCH_GEM5 probe=(\w+) n=(\d+) checksum=(\d+)", text)
    if len(values) != 1 or values[0][0] != probe or int(values[0][1]) != n:
        raise ValueError(f"invalid guest output for {probe}, {n}")
    return int(values[0][2])


# Match the branchless subset in uarch_verify/gem5_gate.cc. Scalar gather loops over mask bits.
BRANCHLESS = frozenset(BASE[i] for i in (0, 1, 2, 3, 7, 8, 10, 11))


def gate(points, width, probe):
    if len(points) != 3 or any(p["checksum"] != p["native"] for p in points):
        raise ValueError("guest checksum mismatch")
    x = [p["n"] for p in points]
    slope, r2, drift = fit(x, [p["numCycles"] for p in points])
    slots = []
    branch, violations = 0, 0
    for a, b in zip(points, points[1:]):
        cycles, idle, committed, renamed, front, squash, misses, orders = [b[k]-a[k] for k in COUNTERS]
        if cycles <= idle or min(renamed, front, squash, misses) < 0 or committed <= 0 or orders != 0:
            raise ValueError(f"invalid differential counters {a} {b}")
        capacity = width * (cycles-idle)
        used = dict(retiring=committed, bad_speculation=max(0, renamed-committed)+width*squash, frontend=width*front)
        used["backend"] = max(0, capacity-sum(used.values()))
        slots.append({k: 100*v/capacity for k, v in used.items()})
        branch = max(branch, misses / (b["n"]-a["n"]))
        violations += orders
    total = max(sum(s.values()) for s in slots)
    if r2 < .999 or drift > .05 or total > 105 or (probe in BRANCHLESS and branch > .005):
        raise ValueError(f"O3 bounds: {r2=} {drift=} {total=} {branch=}")
    return dict(cycles=slope, r_squared=r2, slope_drift=drift, rename_slot_sum_percent=total, slot_percent=slots,
                branch_mispredicts_per_op=branch, mem_order_violations=violations)


def simulate(root, guest, dest, params, mode, probes):
    simulator = prepare_host.find_tool("gem5.opt")[0]
    config = root / "scripts/gem5/o3_sim.py"
    cpus = cores()[:4]
    profiles = params["profiles"][mode]
    jobs = [(profile, name, n) for profile in profiles for name in probes for n in params["iterations"]]
    widths = {}
    for profile in profiles:
        args = ["--dump-profile-json", profile] if root == ledger.REPOSITORY else ["--profile", profile, "--dump-profile-json"]
        widths[profile] = json.loads(output(sys.executable, config, *args))["slot_width"]

    def worker(index):
        for profile, name, n in jobs[index::len(cpus)]:
            directory = dest / profile / name / n
            directory.mkdir(parents=True, exist_ok=True)
            args = ["--probe", name, "--iterations", n]
            native = checksum(output(guest, *args), name, int(n))
            with (directory / "console.log").open("w") as log:
                subprocess.run(["taskset", "-c", str(cpus[index]), simulator, "--outdir", directory,
                                config, "--profile", profile, "--binary", guest, *args],
                               stdout=log, stderr=subprocess.STDOUT, timeout=180, check=True)
            measured = checksum((directory / "console.log").read_text(), name, int(n))
            point = dict(n=int(n), native=native, checksum=measured, **stats((directory / "stats.txt").read_text()))
            (directory / "point.json").write_text(json.dumps(point))

    with concurrent.futures.ThreadPoolExecutor(len(cpus)) as pool:
        list(pool.map(worker, range(len(cpus))))
    table = {}
    for profile in profiles:
        table[profile] = {}
        for name in probes:
            points = [json.loads((dest / profile / name / n / "point.json").read_text()) for n in params["iterations"]]
            try:
                result = gate(points, widths[profile], name)
            except ValueError as error:
                raise ValueError(f"{profile}/{name}: {error}") from error
            table[profile][name] = dict(points=points, width=widths[profile], **result)
    ledger.write_text(dest / "measurements.json", json.dumps(table, indent=2))
    return table


def cpp(ctx):
    (ctx.out_dir / "cpp/measurements.json").unlink(missing_ok=True)
    tree = ledger.build("clang-glibc-release", "uarch_probes", "uarch_gem5_probe", "uarch_verify")
    guest = tree / "src/tools/uarch_gem5_probe"
    table = simulate(ledger.REPOSITORY, guest, ctx.out_dir / "cpp", ctx.parameters, ctx.mode, BASE)
    entries = [row for profile in table.values() for row in profile.values()]
    return dict(profiles=len(table), probes=min(map(len, table.values())), points=min(len(r["points"]) for r in entries),
                r_squared=min(r["r_squared"] for r in entries), checksum_mismatches=sum(
                    p["native"] != p["checksum"] for r in entries for p in r["points"]), failed_probes=0,
                branch_mispredicts_per_op=max(rows[n]["branch_mispredicts_per_op"] for rows in table.values() for n in BRANCHLESS),
                **{key: max(r[key] for r in entries) for key in
                   ("slope_drift", "rename_slot_sum_percent", "mem_order_violations")})


def negative(ctx):
    table = json.loads((ctx.out_dir / "cpp/measurements.json").read_text())
    row = next(iter(table.values()))["flow_select_register_cmp_u64"]
    gate(row["points"], row["width"], "flow_select_register_cmp_u64")
    row["points"][1]["checksum"] ^= 1
    try:
        gate(row["points"], row["width"], "flow_select_register_cmp_u64")
    except ValueError as error:
        if str(error) == "guest checksum mismatch":
            return dict(baseline_accepted=1, mutants_rejected=1, violation="gem5_oracle_or_branch_gate_caught")
        raise
    raise ValueError("corrupted checksum accepted")


def parity(ctx):
    reference, _ = prepare_host.find_reference()
    target = ctx.out_dir / "parity.json"
    subprocess.run([sys.executable, "-B", Path(__file__).with_name("compare_cross_lang.py"),
                    "--cpp", ctx.out_dir / "cpp", "--rust", reference, "--out", ctx.out_dir / "parity.md",
                    "--json-out", target], check=True)
    return json.loads(target.read_text())["metrics"]


if __name__ == "__main__":
    sys.exit(ledger.suite_main(SUITE, {SUITE+".o3_3pt_differential": cpp, SUITE+".cross_lang_uarch_rs": parity,
                                      SUITE+".neg_gem5_checksum_or_branch_regression": negative}))
