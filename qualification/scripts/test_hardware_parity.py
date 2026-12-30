"""Deterministic measurement and rejection tests, without host permissions."""
import json
import subprocess
from unittest.mock import Mock

import pytest

import compare_cross_lang as parity
import ledger
import run_coherence_c2c_tma as hw
import run_gem5_o3_and_parity as o3


def test_hitm():
    report = "  Load Local HITM : 4\n  Load Remote HITM : 15\n  Load Remote HIT : 11\n"
    assert hw.hitm(report) == 19
    for text in ("", report+report, report.replace("15", "-1")):
        with pytest.raises(ValueError):
            hw.hitm(text)


def test_layouts(monkeypatch, tmp_path):
    ctx = ledger.RunContext("quick", tmp_path, True, ledger.check_specs()[hw.SUITE]["parameters"])
    monkeypatch.setattr(hw, "cores", lambda: [1, 4])
    monkeypatch.setattr(hw.prepare_host, "find_tool", lambda *_: ("perf", "sample"))

    checksum = 80000000

    def perf(*cmd):
        if "record" in cmd:
            spacing = int(cmd[cmd.index("--c2c")+1].split("_")[-1])
            return json.dumps(dict(checksum=checksum, spacing=spacing, ops_per_sec=spacing))
        hitm = 20 if "packed_8" in str(cmd) else 1
        return f"Load Local HITM : 0\nLoad Remote HITM : {hitm}\n"

    mocked = Mock(side_effect=perf)
    monkeypatch.setattr(hw, "invoke", mocked)
    result = hw.coherence(ctx, "driver")
    assert mocked.call_count == 12
    assert result["layouts"] == 3 and result["packed_hitm"] == 40
    assert result["isolated_hitm_ratio"] == .05 and result["isolated_throughput_gain"] == 16
    assert result["measurements"]["cache_aligned_64"]["hitm"] == 2
    checksum -= 1
    with pytest.raises(ValueError):
        hw.coherence(ctx, "driver")


def test_math():
    assert hw.fit([1, 5, 9], [5, 13, 21]) == (2, 1, 0)
    slope, r2, drift = hw.fit([1, 5, 9], [5, 13, 25])
    assert slope == 2.5 and r2 < .999 and drift == .5
    with pytest.raises(ValueError):
        hw.fit([1, 1, 1], [0, 1, 2])
    assert hw.ratio([({"median": n}, {"median": 10}) for n in (9, 5, 12)]) == .9


def points(width=8):
    return [dict(n=n, cycles=n*4, branches=n, instructions=n*3, misses=1, active=.999, allocs=0, checksum=n,
                 slot_width=width, raw_cycles=n*5, retired=n*8, dispatched=n*15, frontend=n*5,
                 backend=n*(width*5-25), smt=n*5) for n in (1000, 5000, 9000)]


def test_pmu():
    rows = points()
    result = hw.analyze([rows])
    assert result["cycles_per_op"] == 4 and result["branch_misses_per_op"] == .001
    assert result["tma_sum_percent"] == 100 and result["min_active_ratio"] == .999
    assert result["slot_percent"] == dict(retiring=25, bad_speculation=12.5, frontend=12.5, backend=37.5, smt=12.5)
    assert hw.analyze([points(6)])["tma_sum_percent"] == 100
    slow = [dict(r, cycles=r["n"]*7) for r in rows]
    noisy = [rows[0], rows[1], slow[2]]
    robust = hw.analyze([rows, rows, noisy, slow, slow])
    assert robust["r_squared"] == 1 and robust["slope_drift"] == 0
    assert robust["trial_fits"][2][2] > .05
    rows[1]["n"] += 1
    with pytest.raises(ValueError):
        hw.analyze([rows])


def validate(samples):
    spec = ledger.check_specs()[hw.SUITE]
    ctx = ledger.RunContext("quick", None, True, spec["parameters"])
    return ledger._run_case(ctx, spec, hw.SUITE+".pmu_3pt_branchless_tma",
                            lambda _: dict(points=3, probes=2, **hw.analyze(samples)))


@pytest.mark.parametrize("key", ["frontend", "backend", "smt"])
@pytest.mark.parametrize("factor", [0, 5])
def test_slot_accounting(key, factor):
    rows = points()
    assert validate([rows])["status"] == "PASS"
    for row in rows:
        row[key] *= factor
    result = validate([rows])
    assert result["status"] == "FAIL" and "tma_sum_percent" in result["error"]
    assert not 99 <= result["metrics"]["tma_sum_percent"] <= 101


@pytest.mark.parametrize("key,value,metric", [("allocs", 1, "heap_allocations"), ("active", .95, "min_active_ratio")])
def test_one_bad_point(key, value, metric):
    trials = [points(), points(), points()]
    trials[1][1][key] = value
    result = validate(trials)
    assert result["metrics"][metric] == value and result["status"] == "FAIL" and metric in result["error"]


def test_controls():
    data = {"packed_8": dict(ops_per_sec=10, hitm=10), "isolated_128": dict(ops_per_sec=20, hitm=1)}
    data["packed_8"]["trials"] = [dict(hitm=6, ops_per_sec=9), dict(hitm=4, ops_per_sec=11)]
    result = hw.controls(.001, .4, data)
    assert result["mutants_rejected"] == 2
    assert result["mutant_isolation"]["isolated_hitm_ratio"] == 1.5
    assert result["mutant_isolation"]["isolated_throughput_gain"] == 9/11
    for clean, mutant in ((.01, .4), (.001, .005)):
        with pytest.raises(ValueError):
            hw.controls(clean, mutant, data)
    data["packed_8"]["hitm"] = 0
    with pytest.raises(ValueError):
        hw.controls(.001, .4, data)


def point(n):
    vals = [4*n, 0, n, 2*n, n, 0, 0, 2]
    text = "".join(f"system.cpu.{key} {v} # units\n" for key, v in zip(o3.COUNTERS, vals))
    return dict(n=n, checksum=n, native=n, **o3.stats(text))


def test_o3_gate():
    probe = o3.BASE[0]
    assert o3.checksum(f"UARCH_GEM5 probe={probe} n=000512 checksum=003", probe, 512) == 3
    with pytest.raises(ValueError):
        o3.stats("system.cpu.numCycles 2")
    points = [point(i) for i in (512, 2560, 4608)]
    assert o3.gate(points, 6, probe)["cycles"] == 4
    for key in ("checksum", "numCycles", "iew.memOrderViolationEvents", "commit.branchMispredicts", "rename.renamedInsts"):
        with pytest.raises(ValueError):
            o3.gate([*points[:2], {**points[-1], key: 999999}], 6, probe)


def test_cross_language():
    params = ledger.check_specs()[o3.SUITE]["parameters"]
    def measurements():
        return {name: dict(instructions=3, mca_rthroughput={"znver4": 1, "znver5": 2},
                           gem5_cycles_per_op={"a": 5, "b": 6}, pmu_cycles_per_op=3)
                for name in params["cross_language_probes"]}
    cpp, rust = measurements(), measurements()
    result = parity.compare(params, cpp, rust, ["a", "b"])
    assert result["metrics"] == dict(pairs=12, dimensions=4, shared_runtime_pairs=6, missing=0, failed_pairs=0)
    assert parity.render(result).count(parity.UNSUPPORTED) == 24
    del rust["x86_v3_gather"]["mca_rthroughput"]["znver5"]
    del cpp["bitword_low_matches"]["gem5_cycles_per_op"]["b"]
    rust["bitword_high_matches"]["pmu_cycles_per_op"] = 0
    result = parity.compare(params, cpp, rust, ["a", "b"])
    assert result["metrics"]["failed_pairs"] == 3 and result["metrics"]["missing"] == 2


def test_perf_rejects_multiplexing(monkeypatch):
    monkeypatch.setattr(parity.prepare_host, "find_tool", lambda *_: ("perf", "sample"))
    monkeypatch.setattr(subprocess, "run", Mock(return_value=subprocess.CompletedProcess(
        [], 0, "UARCH_GEM5 probe=test n=1000000 checksum=3", "100;;cycles:u;1;72.4;")))
    with pytest.raises(ValueError):
        parity.native_cycles("guest", "test", 1, {})


def test_disassemble_multiple_returns(monkeypatch):
    monkeypatch.setattr(parity.prepare_host, "find_tool", lambda *_: ("llvm-objdump", "sample"))
    monkeypatch.setattr(parity, "output", Mock(return_value="""0000000000000000 <probe>:
  0: je 0x3 <probe+0x3>
  2: retq
  3: xorl %eax, %eax
  5: retq
  6: nopw 0x0(%rax)
0000000000000008 <next>:
  8: retq
"""))
    assert parity.disassemble(["probe.o"], ["probe"])["probe"] == ["je .Lexit", "retq", "xorl %eax, %eax", "retq"]


def test_oracle_requires_clean_baseline(tmp_path):
    ctx = ledger.RunContext("quick", tmp_path, True, {})
    points = [point(i) for i in (512, 2560, 4608)]
    table = {"profile": {"flow_select_register_cmp_u64": dict(points=points, width=6)}}
    target = tmp_path / "cpp/measurements.json"
    target.parent.mkdir()
    target.write_text(json.dumps(table))
    assert o3.negative(ctx) == dict(baseline_accepted=1, mutants_rejected=1, violation="gem5_oracle_or_branch_gate_caught")
    points[0]["checksum"] ^= 1
    target.write_text(json.dumps(table))
    with pytest.raises(ValueError, match="checksum mismatch"):
        o3.negative(ctx)
