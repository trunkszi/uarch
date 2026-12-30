"""Differential oracles, fuzz targets and sanitizer runs of the formal_fuzz_san suite."""
import json
import re
import shutil
import subprocess
import sys
from xml.etree import ElementTree

import ledger

SUITE = "formal_fuzz_san"
FUZZ_TARGETS = ("host_parsers", "cpuid_policy", "fast_divisor", "bit_algebra", "container_text")
FUZZ_SECONDS = {"quick": 8, "full": 60}
ORACLE_INPUTS = {"quick": 1_000_000, "full": 10_000_000}
# These runs repeat the oracle with other code paths or with instrumentation, which is slower.
VECTOR_INPUTS = {"quick": 100_000, "full": 1_000_000}
SANITIZED_INPUTS = {"quick": 50_000, "full": 500_000}
CONTROL_INPUTS = 1000
THREADS = 8
THREAD_ITERATIONS = {"quick": 100, "full": 1000}
RUN_TIMEOUT = 3600

# Every unit and consteval test that runs. The gate and codegen tools need uninstrumented objects and are not here.
UNIT_TESTS = [
    "smoke_test", "reflect_test", "tier_id_test", "compiled_test", "no_padding_test", "abi_class_test",
    "register_passable_test", "cache_aligned_test", "isolated_test", "pool_index_test", "bit_value_test",
    "bit_word_test", "bit_pattern_test", "bitmap64_test", "bit_ones_test", "flow_predicate_test", "flow_select_test",
    "flow_cold_test", "flow_eager_test", "reduce_lanes_test", "views_test", "vec_test", "inplace_vector_test",
    "fast_divisor_u32_test", "fast_divisor_u64_test", "power_of_two_test", "saturation_test", "prefetch_test",
    "arch_token_test", "arch_tier_test", "arch_entry_test", "arch_kernels_test", "cpuid_test", "quirks_test",
    "policy_test", "host_test", "detect_test", "soa_test", "soa_set_bounds_test", "facade_test", "hash_test",
    "text_test", "assertions_test", "delegate_test", "tier_id_consteval_test", "layout_consteval_test",
    "bits_consteval_test", "flow_consteval_test", "arithmetic_consteval_test", "simd_consteval_test",
    "arch_consteval_test", "soa_consteval_test", "delegate_consteval_test",
]
UBSAN_CONTROL = "ubsan_failure_control"

SANITIZER_REPORT = re.compile(r"ERROR: (?:Address|Leak)Sanitizer|WARNING: ThreadSanitizer|runtime error: ")
FUZZER_REPORT = re.compile(r"ERROR: (?:libFuzzer|AddressSanitizer|LeakSanitizer)|runtime error: ")
FUZZER_DONE = re.compile(r"^Done (\d+) runs in (\d+) second", re.MULTILINE)
FUZZER_SEEDS = re.compile(r"^INFO: seed corpus: files: (\d+) ", re.MULTILINE)


def sanitizer_env(ctx):
    return ledger.clean_env({
        "ASAN_OPTIONS": ctx.parameters["asan_options"],
        "UBSAN_OPTIONS": "print_stacktrace=1:halt_on_error=1",
        # Continue after a race, so that the count covers the whole run. The exit code still reports it.
        "TSAN_OPTIONS": "halt_on_error=0:exitcode=66",
    })


def execute(ctx, name, command, timeout=RUN_TIMEOUT):
    """Run a program under the sanitizer options, keep its output as <name>.log, and return its exit code and output."""
    path = ctx.out_dir / f"{name}.log"
    with path.open("wb") as log:
        code = subprocess.run([str(part) for part in command], cwd=ctx.out_dir, env=sanitizer_env(ctx), timeout=timeout,
                              stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, check=False).returncode
    return code, path.read_text(encoding="utf-8", errors="replace")


# Oracles


def oracle_result(code, output):
    """The counts of a comparison. A program that stopped early or contradicts itself has no result."""
    lines = output.splitlines()
    if code not in (0, 1) or not lines:
        raise RuntimeError(f"the oracle stopped with exit code {code}")
    result = json.loads(lines[-1])
    if (code == 0) != (result["mismatches"] == 0):
        raise RuntimeError(f"exit code {code} contradicts {result['mismatches']} mismatches")
    return result


def run_oracle(ctx, name, driver, count, command="--oracle"):
    code, output = execute(ctx, name, [driver, command, "--count", count])
    result = oracle_result(code, output)
    if result["random_inputs"] != count:
        raise RuntimeError(f"the oracle compared {result['random_inputs']} of {count} inputs")
    return result


def oracle_case(ctx):
    driver = ledger.build("clang-release", "oracle_driver") / "bin/oracle_driver"
    result = run_oracle(ctx, "oracle", driver, ORACLE_INPUTS[ctx.mode])
    levels = {"v3": "x86_v3", "v4": "x86_v4"}
    binaries = ledger.build("fuzz", *(f"vector_oracle_{level}" for level in levels)) / "bin"
    mismatches = result["mismatches"]
    for level, tier in levels.items():
        name = f"vector_oracle_{level}"
        vector = oracle_result(*execute(ctx, name, [binaries / name, VECTOR_INPUTS[ctx.mode]]))
        if vector["compiled_tier"] != tier:
            raise RuntimeError(f"{name} was compiled for {vector['compiled_tier']}")
        mismatches += vector["mismatches"]
    return {"random_inputs": result["random_inputs"], "x86_tiers": result["x86_tiers"], "mismatches": mismatches,
            "compiled_vector_tiers": len(levels)}


# Fuzz targets


def fuzz_result(code, output, seeds):
    """The metrics of one libFuzzer run. Any abnormal end is a crash, also without a known report."""
    loaded = FUZZER_SEEDS.search(output)
    done = FUZZER_DONE.search(output)
    crashes = len(FUZZER_REPORT.findall(output))
    if code != 0:
        crashes = max(crashes, 1)
    elif not done or not loaded or int(loaded[1]) != seeds:
        raise RuntimeError(f"the fuzzer did not finish a run from its {seeds} seeds")
    runs, seconds = map(int, done.groups()) if done else (0, 0)
    return {"runs": runs, "seconds": seconds, "crashes": crashes, "seeds": seeds}


def fuzz_case(target):
    def run(ctx):
        name = f"fuzz_{target}"
        binary = ledger.build("fuzz", name) / "bin" / name
        # libFuzzer writes new inputs into the corpus directory, so the seeds in the repository must not be that directory.
        corpus = ctx.out_dir / "corpus" / target
        shutil.rmtree(corpus, ignore_errors=True)
        shutil.copytree(ledger.ROOT / "fuzz/corpus" / target, corpus)
        seeds = sum(1 for _ in corpus.iterdir())
        seconds = FUZZ_SECONDS[ctx.mode]
        code, output = execute(ctx, name, [
            binary, f"-rss_limit_mb={ctx.parameters['fuzz_rss_limit_mb']}", f"-max_total_time={seconds}",
            f"-artifact_prefix={ctx.out_dir}/{name}-", corpus,
        ], timeout=seconds + 600)
        return fuzz_result(code, output, seeds)

    return run


# Sanitizers


def build_tests(compiler, *targets):
    """Build named tests of the repository itself. The qualification project never builds them."""
    directory = ledger.ROOT / "build" / f"san-{compiler}"
    toolchain = f"{compiler}-glibc"
    configure = [
        "cmake", "-S", ledger.REPOSITORY, "-B", directory, "-G", "Ninja",
        f"-DCMAKE_TOOLCHAIN_FILE={ledger.REPOSITORY / 'cmake/toolchain' / toolchain}.cmake",
        f"-DUARCH_TOOLCHAIN_NAME={toolchain}", "-DCMAKE_BUILD_TYPE=Debug", "-DUARCH_BUILD_TESTS=ON",
        "-DUARCH_BUILD_TOOLS=OFF", "-DUARCH_BUILD_EXAMPLES=OFF", "-DUARCH_ENABLE_SANITIZERS=ON",
    ]
    build = ["cmake", "--build", directory, "--parallel", ledger.BUILD_JOBS, "--target", *targets]
    for command in (configure, build):
        subprocess.run([str(part) for part in command], cwd=ledger.REPOSITORY, env=ledger.build_env(directory),
                       stdin=subprocess.DEVNULL, check=True)
    return directory


def ctest_result(code, junit, expected):
    """The counts of a CTest report. A test that did not run is an error and not a smaller count."""
    failures = reports = 0
    names = []
    for case in ElementTree.fromstring(junit).iter("testcase"):
        names.append(case.get("name"))
        if case.get("status") not in ("run", "fail"):
            raise RuntimeError(f"{names[-1]} did not run")
        failures += case.get("status") == "fail"
        reports += len(SANITIZER_REPORT.findall(case.findtext("system-out") or ""))
    if sorted(names) != sorted(expected):
        raise RuntimeError(f"unexpected set of tests: {sorted(set(names) ^ set(expected))}")
    if (code == 0) != (failures == 0):
        raise RuntimeError(f"CTest exit code {code} contradicts {failures} failures")
    return {"tests": len(names), "failures": failures, "sanitizer_reports": reports}


def sanitizer_case(compiler):
    def run(ctx):
        directory = build_tests(compiler, *UNIT_TESTS)
        junit = ctx.out_dir / f"san_{compiler}.xml"
        junit.unlink(missing_ok=True)
        code, _ = execute(ctx, f"san_{compiler}_tests", [
            "ctest", "--test-dir", directory, "-R", f"^({'|'.join(UNIT_TESTS)})$", "--no-tests=error", "--timeout", "600",
            "--parallel", ledger.BUILD_JOBS, "--test-output-size-passed", 1 << 20, "--test-output-size-failed", 1 << 20,
            "--output-on-failure", "--output-junit", junit,
        ])
        result = ctest_result(code, junit.read_text(encoding="utf-8", errors="replace"), UNIT_TESTS)
        driver = ledger.build(f"{compiler}-asan-ubsan", "oracle_driver") / "bin/oracle_driver"
        name = f"san_{compiler}_oracle"
        count = SANITIZED_INPUTS[ctx.mode]
        code, output = execute(ctx, name, [driver, "--oracle", "--count", count])
        reports = len(SANITIZER_REPORT.findall(output))
        result["sanitizer_reports"] += reports
        # The oracle is one more program that can fail, but it is not one of the counted tests.
        if code != 0:
            result["failures"] += 1
        elif oracle_result(code, output)["sanitizer"] != "address":
            raise RuntimeError("the oracle was built without AddressSanitizer")
        return {**result, "oracle_inputs": count}

    return run


def race_result(code, output, entry_points):
    """The metrics of the thread run. Each entry point counts only if every thread called it in every iteration."""
    races = len(SANITIZER_REPORT.findall(output))
    # ThreadSanitizer prints its summary after the line of the driver.
    line = next((line for line in output.splitlines() if line.startswith('{"threads"')), None)
    if line is None or (code == 0) == (races != 0):
        raise RuntimeError(f"the thread run stopped with exit code {code} and {races} reports")
    result = json.loads(line)
    if result["sanitizer"] != "thread" or result["failures"] != 0:
        raise RuntimeError(f"unusable thread run: {line}")
    calls = result["threads"] * result["iterations"]
    return {"threads": result["threads"], "entry_points": sum(result["calls"].get(name) == calls for name in entry_points),
            "data_races": races}


def race_case(ctx):
    driver = ledger.build("clang-tsan", "oracle_driver") / "bin/oracle_driver"
    code, output = execute(ctx, "san_clang_tsan", [
        driver, "--tsan", "--threads", THREADS, "--iters", THREAD_ITERATIONS[ctx.mode]])
    return race_result(code, output, ctx.parameters["concurrent_entry_points"])


# Negative control


def control_case(ctx):
    """Two defects pass through the same gates as clean programs: a wrong oracle value and a signed overflow."""
    driver = ledger.build("clang-asan-ubsan", "oracle_driver") / "bin/oracle_driver"
    tests = build_tests("clang", "smoke_test", UBSAN_CONTROL)

    def oracle_accepts(name, command):
        return run_oracle(ctx, name, driver, CONTROL_INPUTS, command)["mismatches"] == 0

    def sanitizer_accepts(name):
        binary = next(path for path in tests.rglob(name) if path.is_file())
        code, output = execute(ctx, f"control_{name}", [binary])
        reports = len(SANITIZER_REPORT.findall(output))
        if (code == 0) != (reports == 0):
            raise RuntimeError(f"{name}: exit code {code} with {reports} sanitizer reports")
        return reports == 0

    baseline = oracle_accepts("control_oracle", "--oracle") and sanitizer_accepts("smoke_test")
    rejected = [not oracle_accepts("control_oracle_defect", "--inject-oracle-bug"), not sanitizer_accepts(UBSAN_CONTROL)]
    caught = baseline and all(rejected)
    return {"violation": "oracle_or_ubsan_defect_caught" if caught else "defect_not_caught",
            "baseline_accepted": int(baseline), "mutants_rejected": sum(rejected), "mutants": len(rejected)}


CASES = {
    "oracle_arithmetic_bits_simd": oracle_case,
    **{f"fuzz_{target}": fuzz_case(target) for target in FUZZ_TARGETS},
    "san_clang_asan_ubsan": sanitizer_case("clang"),
    "san_gcc_asan_ubsan": sanitizer_case("gcc"),
    "san_clang_tsan": race_case,
    "neg_oracle_or_ubsan_injected": control_case,
}

if __name__ == "__main__":
    sys.exit(ledger.suite_main(SUITE, {f"{SUITE}.{name}": function for name, function in CASES.items()}))
