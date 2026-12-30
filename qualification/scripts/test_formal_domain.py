"""Offline tests of the formal_fuzz_san and domain_isa_matrix suites. Fake programs replace every build and workload."""
import json
import re
import shutil
import subprocess
from pathlib import Path

import ledger
import pytest
import run_domain_isa_matrix as domain
import run_formal_fuzz_san as formal

SPECS = ledger.check_specs()
FUZZ = Path(ledger.ROOT) / "fuzz"
FUZZ_LOG = """INFO: Seed: 1847130925
INFO: seed corpus: files: 7 min: 3b max: 18b total: 72b rss: 31Mb
#8\tINITED cov: 78 ft: 301 corp: 7/72b exec/s: 0 rss: 32Mb
#1873512\tDONE   cov: 83 ft: 544 corp: 98/2204b lim: 4096 exec/s: 208168 rss: 491Mb
Done 1873512 runs in 9 second(s)
"""
UBSAN_REPORT = "smoke_test.cc:50:16: runtime error: signed integer overflow: 2147483647 + 1 cannot be represented\n"
ASAN_REPORT = "==7==ERROR: AddressSanitizer: heap-use-after-free on address 0x5020\nSUMMARY: AddressSanitizer\n"
RACE_REPORT = "WARNING: ThreadSanitizer: data race (pid=7)\nSUMMARY: ThreadSanitizer: data race\n"


class Programs:
    """Stands in for subprocess.run. A rule maps the name of a program to its exit code and output."""

    def __init__(self):
        self.calls = []
        self.rules = {}

    def __call__(self, command, *, env, stdin, stdout=None, cwd=None, check=False, **options):
        assert "LD_PRELOAD" not in env and stdin is subprocess.DEVNULL
        self.calls.append(command)
        words = command[3:] if command[0] == "taskset" else command
        code, output = self.rules[Path(words[0]).name](command)
        if stdout is not None:
            stdout.write(output.encode())
        assert not (check and code)
        return subprocess.CompletedProcess(command, code, output, "")

    def named(self, name):
        return [command for command in self.calls if Path(command[0]).name == name]


def oracle(command):
    """Imitates the oracle driver, including the defect that the control asks for."""
    if command[1] == "--tsan":
        threads, iterations = int(command[3]), int(command[5])
        calls = dict.fromkeys(SPECS["formal_fuzz_san"]["parameters"]["concurrent_entry_points"], threads * iterations)
        return 0, json.dumps({"threads": threads, "iterations": iterations, "calls": calls, "failures": 0,
                              "sanitizer": "thread"}) + "\n"
    mismatches = 4 if command[1] == "--inject-oracle-bug" else 0
    sanitizer = "address" if "asan" in command[0] else "none"
    return int(mismatches != 0), json.dumps({"random_inputs": int(command[3]), "x86_tiers": 4, "mismatches": mismatches,
                                             "sanitizer": sanitizer}) + "\n"


def junit(names, status="run", output=""):
    body = f'status="{status}"><system-out>{output}</system-out></testcase>'
    return "<testsuite>" + "".join(f'<testcase name="{name}" {body}' for name in names) + "</testsuite>"


def ctest(command):
    Path(command[command.index("--output-junit") + 1]).write_text(junit(formal.UNIT_TESTS))
    return 0, ""


def cmake(command):
    if "--build" in command:
        binaries = Path(command[2]) / "bin"
        binaries.mkdir(parents=True, exist_ok=True)
        for name in command[command.index("--target") + 1:]:
            (binaries / name).touch()
    return 0, ""


def fuzzer(command):
    corpus = Path(command[-1])
    seeds = len(list(corpus.iterdir()))
    (corpus / "found-by-the-fuzzer").touch()
    # libFuzzer checks the time after a run, so it ends one second late.
    seconds = next(int(word.partition("=")[2]) + 1 for word in command if word.startswith("-max_total_time="))
    return 0, FUZZ_LOG.replace("files: 7", f"files: {seeds}").replace("in 9 second", f"in {seconds} second")


def vector_oracle(command):
    return 0, json.dumps({"compiled_tier": f"x86_{command[0][-2:]}", "random_inputs": int(command[1]), "mismatches": 0})


DOMAIN_RESULTS = {
    "--cpuinfo-fsm": {"evidence_kinds": 4, "flag_aliases": 5, "rejected_records": 21, "affinity_changes_rejected": 6,
                      "failures": 0},
    "--wide-quirks": {"downclocking_models": 8, "combinations": 123, "mismatches": 0},
    "--aarch64-hwcap": {"combinations": 16, "mismatches": 0},
    "--neg-unverified": {"baseline_accepted": 1, "mutants": 4, "mutants_rejected": 4},
}


def domain_driver(command):
    if command[-1] != "--live-affinity":
        return 0, json.dumps(DOMAIN_RESULTS[command[-1]]) + "\n"
    cpus = command[2]
    return 0, json.dumps({"cpus": len(cpus.split(",")), "evidence": domain.expected_evidence(cpus),
                          "degraded": False}) + "\n"


@pytest.fixture
def programs(tmp_path, monkeypatch):
    root = tmp_path / "qualification"
    shutil.copytree(ledger.ROOT / "spec", root / "spec")
    shutil.copytree(FUZZ / "corpus", root / "fuzz/corpus")
    fake = Programs()
    fake.rules = {"cmake": cmake, "ctest": ctest, "oracle_driver": oracle, "domain_driver": domain_driver,
                  "vector_oracle_v3": vector_oracle, "vector_oracle_v4": vector_oracle,
                  "smoke_test": lambda _: (0, ""), formal.UBSAN_CONTROL: lambda _: (1, UBSAN_REPORT),
                  **{f"fuzz_{target}": fuzzer for target in formal.FUZZ_TARGETS}}
    monkeypatch.setattr(ledger, "ROOT", root)
    monkeypatch.setattr(ledger, "LOCK_PATH", tmp_path / "lock")
    monkeypatch.setattr(subprocess, "run", fake)
    monkeypatch.setenv("LD_PRELOAD", "allocator.so")
    monkeypatch.delenv("QUAL_LOCK_HELD", raising=False)
    return fake


def context(module, tmp_path, mode="quick"):
    out = tmp_path / "out"
    out.mkdir(exist_ok=True)
    return ledger.RunContext(mode, out, True, SPECS[module.SUITE]["parameters"])


def run_suite(module, out, mode="quick"):
    functions = {f"{module.SUITE}.{name}": function for name, function in module.CASES.items()}
    code = ledger.suite_main(module.SUITE, functions, ["--mode", mode, "--out-dir", str(out), "--strict-tools"])
    rows = ledger.read_ledger(out / ledger.RESULTS)
    return code, {row["case_id"].partition(".")[2]: row for row in rows}


# Whole suites


@pytest.mark.parametrize("module", [formal, domain])
@pytest.mark.parametrize("mode", ledger.MODES)
def test_clean_suite_is_reconciled(module, mode, programs, tmp_path):
    code, rows = run_suite(module, tmp_path / "out", mode)
    spec = SPECS[module.SUITE]
    assert code == 0, [row["error"] for row in rows.values()]
    assert [f"{module.SUITE}.{name}" for name in rows] == [*spec["cases"], *spec["negative_controls"]]
    assert [row["status"] for row in rows.values()] == ["PASS"] * len(spec["cases"]) + ["NEG_CAUGHT"]


def test_every_build_names_its_targets(programs, tmp_path):
    for module in (formal, domain):
        run_suite(module, tmp_path / module.SUITE)
    builds = [command for command in programs.named("cmake") if "--build" in command]
    assert builds
    for command in builds:
        targets = command[command.index("--target") + 1:]
        assert targets and not {"all", "clean", "uarch_verify_test", "uarch_verify_all"} & set(targets)
        assert command[command.index("--parallel") + 1] == "3"
    for command in programs.named("ctest"):
        assert re.fullmatch(r"\^\([a-z0-9_|]+\)\$", command[command.index("-R") + 1])
        assert "--no-tests=error" in command


@pytest.mark.parametrize(("program", "code", "output", "case"), [
    ("oracle_driver", 1, '{"random_inputs": 1000000, "x86_tiers": 4, "mismatches": 1}', "oracle_arithmetic_bits_simd"),
    ("vector_oracle_v4", 1, '{"compiled_tier": "x86_v4", "mismatches": 2}', "oracle_arithmetic_bits_simd"),
    ("fuzz_bit_algebra", 77, "==7== ERROR: libFuzzer: deadly signal\n", "fuzz_bit_algebra"),
    ("smoke_test", 1, ASAN_REPORT, "neg_oracle_or_ubsan_injected"),
    (formal.UBSAN_CONTROL, 0, "", "neg_oracle_or_ubsan_injected"),
])
def test_defect_fails_the_suite(program, code, output, case, programs, tmp_path):
    programs.rules[program] = lambda _: (code, output)
    exit_code, rows = run_suite(formal, tmp_path / "out")
    assert exit_code == 1 and rows[case]["status"] == "FAIL"


# Oracles


@pytest.mark.parametrize(("code", "output"), [
    (134, '{"mismatches": 0}'), (0, ""), (0, '{"mismatches": 3}'), (1, '{"mismatches": 0}'), (0, "Segmentation fault")])
def test_unusable_oracle_output_is_rejected(code, output):
    with pytest.raises((RuntimeError, ValueError)):
        formal.oracle_result(code, output)


def test_oracle_must_compare_every_input(programs, tmp_path):
    programs.rules["oracle_driver"] = lambda _: (0, '{"random_inputs": 10, "x86_tiers": 4, "mismatches": 0}')
    with pytest.raises(RuntimeError, match="10 of 1000000"):
        formal.oracle_case(context(formal, tmp_path))


def test_vector_oracle_must_be_compiled_for_its_tier(programs, tmp_path):
    programs.rules["vector_oracle_v4"] = lambda _: (0, '{"compiled_tier": "x86_v3", "mismatches": 0}')
    with pytest.raises(RuntimeError, match="compiled for x86_v3"):
        formal.oracle_case(context(formal, tmp_path))


# Fuzz targets


def test_finished_fuzz_run():
    assert formal.fuzz_result(0, FUZZ_LOG, 7) == {"runs": 1873512, "seconds": 9, "crashes": 0, "seeds": 7}


@pytest.mark.parametrize("report", [
    "==7== ERROR: libFuzzer: deadly signal", "==7== ERROR: libFuzzer: out-of-memory (used: 1100Mb; limit: 1024Mb)",
    "==7==ERROR: AddressSanitizer: container-overflow", "a.hpp:1:2: runtime error: shift exponent 64 is too large", "Killed"])
def test_abnormal_end_is_a_crash(report):
    log = FUZZ_LOG.partition("#1873512")[0] + report + "\n"
    assert formal.fuzz_result(77, log, 7)["crashes"] == 1


@pytest.mark.parametrize(("log", "seeds"), [
    (FUZZ_LOG.replace("Done", "Stopped"), 7), (FUZZ_LOG, 8), (FUZZ_LOG.replace("seed corpus", "no corpus"), 7), ("", 0)])
def test_incomplete_fuzz_run_is_rejected(log, seeds):
    with pytest.raises(RuntimeError, match="did not finish"):
        formal.fuzz_result(0, log, seeds)


@pytest.mark.parametrize(("mode", "seconds"), [("quick", 8), ("full", 60)])
def test_fuzz_limits_and_corpus_isolation(mode, seconds, programs, tmp_path):
    seeds = ledger.ROOT / "fuzz/corpus/fast_divisor"
    before = {path.name: path.read_bytes() for path in seeds.iterdir()}
    ctx = context(formal, tmp_path, mode)
    formal.fuzz_case("fast_divisor")(ctx)
    # A second run in the same directory starts from the seeds and not from the inputs of the first run.
    assert formal.fuzz_case("fast_divisor")(ctx)["seeds"] == len(before)
    command = programs.named("fuzz_fast_divisor")[0]
    assert {"-rss_limit_mb=1024", f"-max_total_time={seconds}"} <= set(command)
    assert Path(command[-1]).is_relative_to(ctx.out_dir)
    assert {path.name: path.read_bytes() for path in seeds.iterdir()} == before


def test_seeds_are_compact_and_complete():
    assert {path.name for path in (FUZZ / "corpus").iterdir()} == set(formal.FUZZ_TARGETS)
    for target in formal.FUZZ_TARGETS:
        assert (FUZZ / f"fuzz_{target}.cc").is_file()
        sizes = [path.stat().st_size for path in (FUZZ / "corpus" / target).iterdir()]
        assert sizes and 0 < min(sizes) and max(sizes) < 256


# Sanitizers


def test_named_tests_match_the_repository():
    registered = set()
    for name in ("unit", "consteval"):
        text = (ledger.REPOSITORY / "tests" / name / "CMakeLists.txt").read_text()
        without_tools = re.sub(r"if\(TARGET uarch_verify\).*?endif\(\)", "", text, flags=re.DOTALL)
        registered |= set(re.findall(r"uarch_add_test\((\w+)", without_tools))
    assert len(formal.UNIT_TESTS) == len(set(formal.UNIT_TESTS)) >= 46
    assert registered and registered <= set(formal.UNIT_TESTS)
    assert not [name for name in formal.UNIT_TESTS if name.startswith("uarch_verify")]


def test_sanitizer_reports_are_counted():
    names = ["a_test", "b_test"]
    assert formal.ctest_result(0, junit(names), names) == {"tests": 2, "failures": 0, "sanitizer_reports": 0}
    # A program can print a report and still succeed.
    assert formal.ctest_result(0, junit(names, output=UBSAN_REPORT), names)["sanitizer_reports"] == 2
    assert formal.ctest_result(8, junit(names, "fail", ASAN_REPORT), names) == {
        "tests": 2, "failures": 2, "sanitizer_reports": 2}


@pytest.mark.parametrize(("code", "report", "message"), [
    (0, junit(["a_test"]), "unexpected set"), (0, junit(["a_test", "b_test", "c_test"]), "unexpected set"),
    (0, junit(["a_test", "a_test"]), "unexpected set"), (0, junit(["a_test", "b_test"], "disabled"), "did not run"),
    (0, junit(["a_test", "b_test"], "notrun"), "did not run"), (8, junit(["a_test", "b_test"]), "contradicts")])
def test_partial_test_run_is_rejected(code, report, message):
    with pytest.raises(RuntimeError, match=message):
        formal.ctest_result(code, report, ["a_test", "b_test"])


@pytest.mark.parametrize("compiler", ["clang", "gcc"])
def test_sanitizer_case_includes_the_oracle(compiler, programs, tmp_path):
    ctx = context(formal, tmp_path)
    assert formal.sanitizer_case(compiler)(ctx)["tests"] == len(formal.UNIT_TESTS)
    configure = next(command for command in programs.named("cmake") if "-DUARCH_BUILD_TESTS=ON" in command)
    assert {"-DUARCH_ENABLE_SANITIZERS=ON", "-DUARCH_BUILD_TOOLS=OFF",
            f"-DUARCH_TOOLCHAIN_NAME={compiler}-glibc"} <= set(configure)
    assert configure[configure.index("-B") + 1] == str(ledger.ROOT / "build" / f"san-{compiler}")
    programs.rules["oracle_driver"] = lambda _: (1, ASAN_REPORT)
    result = formal.sanitizer_case(compiler)(ctx)
    assert (result["failures"], result["sanitizer_reports"]) == (1, 1)
    programs.rules["oracle_driver"] = lambda _: (0, '{"random_inputs": 1, "mismatches": 0, "sanitizer": "none"}')
    with pytest.raises(RuntimeError, match="without AddressSanitizer"):
        formal.sanitizer_case(compiler)(ctx)


def test_sanitizer_options(monkeypatch, tmp_path):
    monkeypatch.setenv("LD_PRELOAD", "allocator.so")
    env = formal.sanitizer_env(context(formal, tmp_path))
    assert "LD_PRELOAD" not in env
    assert env["ASAN_OPTIONS"] == "detect_container_overflow=1"
    assert env["UBSAN_OPTIONS"] == "print_stacktrace=1:halt_on_error=1"


def race_output(**changes):
    names = SPECS["formal_fuzz_san"]["parameters"]["concurrent_entry_points"]
    return json.dumps({"threads": 8, "iterations": 10, "calls": dict.fromkeys(names, 80), "failures": 0,
                       "sanitizer": "thread", **changes}) + "\n"


def test_races_and_entry_points_are_counted():
    names = SPECS["formal_fuzz_san"]["parameters"]["concurrent_entry_points"]
    assert formal.race_result(0, race_output(), names) == {"threads": 8, "entry_points": 4, "data_races": 0}
    summary = "ThreadSanitizer: reported 2 warnings\n"
    assert formal.race_result(66, RACE_REPORT * 2 + race_output() + summary, names)["data_races"] == 2
    partial = race_output(calls={**dict.fromkeys(names, 80), "detect": 79})
    assert formal.race_result(0, partial, names)["entry_points"] == 3


@pytest.mark.parametrize(("code", "output"), [
    (0, ""), (1, race_output(failures=1)), (0, race_output(failures=1)), (0, race_output(sanitizer="none")),
    (0, RACE_REPORT + race_output()), (139, race_output())])
def test_unusable_thread_run_is_rejected(code, output):
    with pytest.raises(RuntimeError):
        formal.race_result(code, output, SPECS["formal_fuzz_san"]["parameters"]["concurrent_entry_points"])


# Negative control of the formal suite


def test_formal_control_uses_both_gates(programs, tmp_path):
    result = formal.control_case(context(formal, tmp_path))
    assert result == {"violation": "oracle_or_ubsan_defect_caught", "baseline_accepted": 1, "mutants_rejected": 2,
                      "mutants": 2}
    assert [command[1] for command in programs.named("oracle_driver")] == ["--oracle", "--inject-oracle-bug"]


def test_formal_control_reports_an_escape(programs, tmp_path):
    programs.rules["oracle_driver"] = lambda command: oracle([command[0], "--oracle", *command[2:]])
    result = formal.control_case(context(formal, tmp_path))
    assert (result["violation"], result["mutants_rejected"]) == ("defect_not_caught", 1)


# Execution domain


@pytest.mark.parametrize(("readable", "evidence"), [(True, "PerCpuCpuidDevice"), (False, "ProcCpuinfoCrossChecked")])
def test_expected_evidence_depends_on_the_devices(readable, evidence, monkeypatch):
    monkeypatch.setattr(domain.os, "access", lambda *_: readable)
    assert domain.expected_evidence("0") == "DirectSingleton"
    assert domain.expected_evidence("0,1") == evidence


@pytest.mark.parametrize(("change", "metric"), [
    ({"evidence": "UnverifiedFallback", "degraded": True}, "unverified_domains"), ({"cpus": 7}, "failures"),
    ({"evidence": "LinuxHwcap"}, "failures")])
def test_live_domain_problems_are_counted(change, metric, programs, tmp_path):
    def changed(command):
        code, output = domain_driver(command)
        return code, json.dumps({**json.loads(output), **change})

    programs.rules["domain_driver"] = changed
    result = domain.live_case(context(domain, tmp_path))
    assert result["domains"] == 2 and result[metric] == 2
    assert [command[:3] for command in programs.named("taskset")] == [
        ["taskset", "--cpu-list", "0"], ["taskset", "--cpu-list", "0,1"]]


@pytest.mark.parametrize(("code", "output"), [
    (2, ""), (134, '{"failures": 0}'), (1, '{"failures": 0}'), (0, '{"failures": 1}')])
def test_unusable_domain_output_is_rejected(code, output, programs, tmp_path):
    programs.rules["domain_driver"] = lambda _: (code, output)
    with pytest.raises(RuntimeError):
        domain.counted_case("--cpuinfo-fsm", "failures")(context(domain, tmp_path))


@pytest.mark.parametrize("change", [{"baseline_accepted": 0}, {"mutants_rejected": 3}])
def test_domain_control_reports_an_escape(change, programs, tmp_path):
    programs.rules["domain_driver"] = lambda _: (1, json.dumps({**DOMAIN_RESULTS["--neg-unverified"], **change}))
    code, rows = run_suite(domain, tmp_path / "out")
    row = rows["neg_unverified_domain_mint"]
    assert code == 1 and row["status"] == "FAIL" and "unverified_domain_accepted" in row["error"]
