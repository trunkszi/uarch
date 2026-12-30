"""Compile-time contracts and external consumer checks."""
import json
import re
import subprocess
from functools import cache

import ledger
import prepare_host

ROOT = ledger.REPOSITORY
DETAIL = ledger.ROOT / "bins/codegen_detail"
SUITE = "compile_contract"


@cache
def tool(name):
    rules = ledger.check_specs()
    pattern = next(spec["tools"][name] for spec in rules.values() if name in spec["tools"])
    return prepare_host.find_tool(name, pattern)[0]


def run(directory, args, *, reject=None, timeout=300):
    env = ledger.build_env(directory)
    result = subprocess.run(args, cwd=directory, env=env, stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=timeout)
    if reject is not None:
        if result.returncode == 1 and re.search(r"error:.*" + reject, result.stdout):
            return result.stdout
        raise ValueError(f"expected diagnostic {reject}, exit {result.returncode}: {result.stdout[-1600:]}")
    if result.returncode:
        raise RuntimeError(f"{args[0]} exited {result.returncode}: {result.stdout[-2400:]}")
    return result.stdout


def compiler(cc):
    flags = ["-freflection-latest", "-stdlib=libc++"] if cc == "clang-glibc" else ["-freflection"]
    return [tool(cc), "-std=c++26", *flags, "-O3", "-fno-lto", "-fno-exceptions", "-fno-rtti",
            "-I", ROOT / "include", "-B/usr/lib/x86_64-linux-gnu",
            "-idirafter", "/usr/include/x86_64-linux-gnu", "-idirafter", "/usr/include"]


def link(directory, cc, objects, exe):
    flags = ["-fuse-ld=lld", "-stdlib=libc++"] if cc == "clang-glibc" else []
    run(directory, [tool(cc), *flags, "-B/usr/lib/x86_64-linux-gnu", "-Wl,--sysroot=/",
                    "-L/usr/lib/x86_64-linux-gnu", "-Wl,--dynamic-linker=/lib64/ld-linux-x86-64.so.2",
                    *objects, "-o", exe])


def configure(directory, cc, source, *options):
    return run(directory, ["cmake", "-S", source, "-B", directory, "-G", "Ninja",
                           f"-DCMAKE_TOOLCHAIN_FILE={ROOT}/cmake/toolchain/{cc}.cmake",
                           f"-DUARCH_TOOLCHAIN_NAME={cc}", "-DCMAKE_BUILD_TYPE=Release", *options])


OPTIONS = ["-DUARCH_BUILD_TOOLS=OFF", "-DUARCH_BUILD_EXAMPLES=OFF", "-DUARCH_BUILD_BENCHES=OFF"]


def fixture_names(report):
    tests = json.loads(report)["tests"]
    names = [test["name"] for test in tests]
    if not names or len(set(names)) != len(names) or any(not re.fullmatch(r"\w+", n) for n in names):
        raise ValueError("invalid compile_fail selection")
    return names


def fixtures(ctx):
    counts = []
    for cc in ctx.parameters["compilers"]:
        directory = ledger.ROOT / "build" / f"compile-fail-{cc}"
        configure(directory, cc, ROOT, *OPTIONS, "-DUARCH_BUILD_TESTS=ON", "-DUARCH_INSTALL_PACKAGE=OFF")
        test = ["ctest", "--test-dir", directory, "-L", "^compile_fail$"]
        names = fixture_names(run(directory, [*test, "-R", "^.+$", "--show-only=json-v1"]))
        # Each CTest entry builds just its own expected-failure target and checks the diagnostic.
        output = run(directory, [*test, "-R", "^(" + "|".join(names) + ")$", "--output-on-failure",
                                 "--no-tests=error"], timeout=1800)
        (directory / "fixtures.log").write_text(output)
        if sorted(re.findall(r"Test +#\d+: (\w+) .*Passed", output)) != sorted(names):
            raise ValueError("incomplete compile-fail run")
        counts.append(len(names))
    return dict(compilers=len(counts), fixtures_per_compiler=min(counts), unexpected_results=0)


def parity(ctx):
    directory = ctx.out_dir / "build"
    families = ctx.parameters["parity_families"]
    for cc in ctx.parameters["compilers"]:
        obj = directory / f"{cc}.o"
        exe = directory / f"parity-{cc}"
        run(directory, [tool("ccache"), *compiler(cc), "-c", DETAIL / "parity.cc", "-o", obj])
        link(directory, cc, [obj], exe)
        if run(directory, [exe]).splitlines() != families:
            raise ValueError(f"{cc}: incomplete family checks")
    return dict(families=len(families), mismatches=0)


def purity(ctx):
    directory = ctx.out_dir / "build"
    headers, _ = prepare_host.system_headers()
    checked = 0
    for header in ctx.parameters["headers_without_meta"]:
        source = directory / "purity.cc"
        directory.mkdir(parents=True, exist_ok=True)
        source.write_text(f"#include <{header}>\n")
        output = run(directory, [tool("clang-tidy-23"), "--warnings-as-errors=*", "--header-filter=.*",
                                 source, "--", "-std=c++26", "-nostdinc++", "-isystem", headers,
                                 "-I", ROOT / "include", "-fno-exceptions", "-fno-rtti"])
        if re.search(r"warning:|error:|skipping|skipped", output, re.I):
            raise ValueError(f"{header}: {output[-1000:]}")
        checked += 1
    return dict(headers=checked, diagnostics=0, skipped=0)


def consumers(ctx):
    checked = 0
    for cc in ctx.parameters["compilers"]:
        directory = ctx.out_dir / "build" / cc
        prefix = directory / "prefix"
        configure(directory, cc, ROOT, *OPTIONS, "-DUARCH_BUILD_TESTS=OFF", "-DUARCH_INSTALL_PACKAGE=ON",
                  f"-DCMAKE_INSTALL_PREFIX={prefix}")
        run(directory, ["cmake", "--build", directory, "--target", "uarch_detect"])
        run(directory, ["cmake", "--install", directory])
        external = directory / "consumer"
        configure(external, cc, DETAIL.parent / "consumer_check", f"-DPACKAGE_PREFIX={prefix}")
        for target in ctx.parameters["consumer_targets"]:
            exe = "check_" + target.split("::")[1]
            run(external, ["cmake", "--build", external, "--target", exe])
            run(external, [external / exe])
            checked += 1
    return dict(consumers=checked, failures=0)


def negative(ctx):
    directory = ctx.out_dir / "build"
    rejected = 0
    for cc in ctx.parameters["compilers"]:
        args = [*compiler(cc), "-fsyntax-only", DETAIL / "constraints.cc"]
        run(directory, args)
        for macro, diagnostic in [("FORGE", "capability tokens come from"), ("POINTER", "pointer storage")]:
            run(directory, [*args, "-D" + macro], reject=diagnostic)
            rejected += 1
    return dict(baseline_accepted=1, mutants_rejected=rejected, violation="compile_contract_rejection_caught")


if __name__ == "__main__":
    raise SystemExit(ledger.suite_main(SUITE, {
        SUITE + ".consteval_runtime_parity": parity,
        SUITE + ".compile_fail_matrix": fixtures,
        SUITE + ".no_meta_header_purity": purity,
        SUITE + ".install_find_package": consumers,
        SUITE + ".neg_forged_token_or_padding_escape": negative,
    }))
