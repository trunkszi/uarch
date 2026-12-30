"""Audit the production gate table against independent CPU-specific objects."""
import json
import re
from concurrent.futures import ThreadPoolExecutor

import ledger
from run_compile_contract import DETAIL, ROOT, compiler, link, run, tool

SUITE = "abi_codegen_matrix"
CLANG = "clang-glibc"
GCC = "gcc-glibc"
PROBES = ROOT / "src/probes"


def build_checker(directory, cc):
    verifier = ROOT / "src/tools/uarch_verify"
    tools = tool("llvm-objdump").parent
    for name in ("llvm-nm", "llvm-size", "llvm-readobj", CLANG):
        if tool(name).parent != tools:
            raise ValueError("inconsistent LLVM tool directory")
    directory.mkdir(parents=True, exist_ok=True)
    values = dict(root=str(ROOT), tools=str(tools), objects="", compiler=cc,
                  flags=" ".join(map(str, compiler(cc)[1:])))
    (directory / "uarch_verify_config.hpp").write_text(
        "namespace uarch::verify::config {\n" + "".join(
            f"inline constexpr auto {key}={json.dumps(value)};\n" for key, value in values.items()) + "}\n")
    sources = [DETAIL / "audit.cc", *(verifier / f"{name}.cc" for name in
                                     ("asm_gate", "abi_gate", "process_io", "mca_size_gate"))]

    def compile_one(source):
        obj = directory / (source.name + ".o")
        run(directory, [tool("ccache"), *compiler(cc), "-I", verifier, "-I", directory,
                        "-ffunction-sections", "-c", source, "-o", obj])
        return obj

    with ThreadPoolExecutor(max_workers=int(ledger.BUILD_JOBS)) as pool:
        objects = list(pool.map(compile_one, sources))
    exe = directory / "audit"
    link(directory, cc, ["-Wl,--gc-sections", *objects], exe)
    return exe


def compile_probes(directory, cc, cpu):
    args = [tool("ccache"), *compiler(cc), "-march=" + cpu, "-ffunction-sections", "-fdata-sections"]

    def compile_one(source):
        obj = directory / (source.name + ".o")
        run(directory, [*args, "-c", source, "-o", obj])
        if cc == CLANG:
            ir_path = obj.with_suffix(".o.ll")
            run(directory, [*args, "-S", "-emit-llvm", source, "-o", ir_path])
            if re.search(r"= [us]div\b", ir_path.read_text()):
                raise ValueError(f"unexpected integer division in {ir_path.name}")
        sections = run(directory, [tool("llvm-readobj"), "--sections", obj])
        if ".eh_frame_hdr" in sections or ".gcc_except_table" in sections:
            raise ValueError(f"unexpected unwind section in {obj.name}")
        return obj

    with ThreadPoolExecutor(max_workers=int(ledger.BUILD_JOBS)) as pool:
        return list(pool.map(compile_one, sorted(PROBES.glob("*.cc"))))


def cross(ctx):
    directory = ctx.out_dir / "build/cross"
    shapes = ctx.parameters["cross_abi_shapes"]
    for cc in (CLANG, GCC):
        for role in ("caller", "callee"):
            run(directory, [tool("ccache"), *compiler(cc), "-c", DETAIL / f"{role}.cc",
                            "-o", f"{cc}-{role}.o"])
    for caller, callee in ((CLANG, GCC), (GCC, CLANG)):
        exe = directory / caller
        link(directory, caller, [f"{caller}-caller.o", f"{callee}-callee.o"], exe)
        if run(directory, [exe]).splitlines() != shapes:
            raise ValueError(f"incomplete ABI checks from {caller}")
    return dict(shapes=len(shapes), mismatches=0)


def arm(ctx):
    # abi_gate compares six native classifier assertions with freestanding AArch64 IR.
    shapes = ["RegisterPair", "FloatPair", "OverAlignedFloat", "EmptyAndDouble", "NuaFloatPair", "Empty"]
    if shapes != ctx.parameters["aarch64_shapes"]:
        raise ValueError("AAPCS64 classifier inventory changed")
    directory = ctx.out_dir / "build" / CLANG
    exe = build_checker(directory, CLANG)
    objects = compile_probes(directory / "x86-64", CLANG, "x86-64")
    run(directory, [exe, "aapcs", *objects])
    return dict(shapes=len(shapes), mismatches=0)


def branch_weights(ir, name):
    body = re.search(r"^define [^\n]*@" + re.escape(name) + r"\(.*?^}", ir, re.M | re.S)
    if not body:
        raise ValueError(f"missing function {name}")
    ids = re.findall(r"^\s*br i1 [^\n]*!prof !(\d+)", body[0], re.M)
    if len(ids) != 1:
        raise ValueError(f"expected one weighted branch in {name}")
    metadata = re.search(r"^!" + ids[0] +
                         r' = !\{!"branch_weights", (?:!"expected", )?i32 (\d+), i32 (\d+)\}', ir, re.M)
    if not metadata:
        raise ValueError(f"missing weights for {name}")
    return tuple(map(int, metadata.groups()))


def direction(ir, name):
    yes, no = branch_weights(ir, name)
    return {"flow_likely": yes > no, "flow_unlikely": yes < no}[name]


def instructions(text, symbol, *, labels=False):
    match = re.search(r"<" + re.escape(symbol) + r">:\n((?:[ \t]*[0-9a-f]+:[^\n]+\n?)+)", text)
    if not match:
        raise ValueError(f"missing assembly for {symbol}")
    lines = []
    for line in match[1].splitlines():
        address, body = line.split(":", 1)
        instruction = body.split("#")[0].strip()
        if labels:
            # LLVM MCA needs local labels for the back edges in byte loops.
            instruction = re.sub(r"0x([0-9a-f]+) <[^>]+>", r".Lpc_\1", instruction)
            instruction = f".Lpc_{address.strip()}: {instruction}"
        lines.append(instruction)
    return lines


def opcode_errors(lines, budget):
    if not lines:
        raise ValueError("empty assembly")
    mnemonics = [line.split()[0] for line in lines]

    def present(op):
        if op == "jcc":
            return any(m.startswith("j") and not m.startswith("jmp") for m in mnemonics)
        return any(m.startswith(op) for m in mnemonics)

    errors = [op for op in budget["forbidden"] if present(op)]
    errors.extend("missing " + op for op in budget.get("required", []) if not present(op))
    if len(lines) > budget.get("max_instructions", len(lines)):
        errors.append("max_instructions")
    return errors


def throughput(text):
    match = re.search(r"^Block RThroughput:\s*([0-9]+(?:\.[0-9]+)?)\s*$", text, re.M)
    if not match or float(match[1]) <= 0:
        raise ValueError("missing or invalid throughput")
    return float(match[1])


def disassemble(directory, obj, name):
    return instructions(run(directory, [tool("llvm-objdump"), "-d", "--no-show-raw-insn",
                                        "--disassemble-symbols=" + name, obj]), name)


def measure(directory, name, lines, models, limits):
    source = directory / (name + ".s")
    source.write_text("\n".join(lines) + "\n")
    for model in models:
        output = run(directory, [tool("llvm-mca"), "-mcpu=" + model, source])
        (directory / f"{name}-{model}.txt").write_text(output)
        value = throughput(output)
        if model in limits and value > limits[model]:
            raise ValueError(f"{name} {model}: {value} > {limits[model]}")


def audit_cpu(directory, exe, cc, cpu, params):
    objects = compile_probes(directory, cc, cpu)
    if cc == CLANG:
        ir = (directory / "flow_probes.cc.o.ll").read_text()
        for name in params["branch_weight_probes"]:
            if not direction(ir, name):
                raise ValueError(f"{cpu}: wrong direction for {name}")
    for name, budget in params["codegen_budgets"][cc].items():
        source = "flow" if name.startswith("flow_") else "arithmetic"
        lines = disassemble(directory, directory / f"{source}_probes.cc.o", name)
        errors = opcode_errors(lines, budget)
        if errors:
            raise ValueError(f"{cpu} {name}: {errors}")
        measure(directory, name, lines, params["mca_cpus"], budget["max_rthroughput"])
    name = "hash_fnv1a64_16"
    dump = run(directory, [tool("llvm-objdump"), "-d", "--no-show-raw-insn",
                           "--disassemble-symbols=" + name, directory / "layout_probes.cc.o"])
    lines = instructions(dump, name, labels=True)
    if any(re.search(r"\b(?:push|pop)\w*|%r(?:sp|bp)\b", line) for line in lines):
        raise ValueError(f"{name}: stack use")
    measure(directory, name, lines, params["mca_cpus"],
            {"znver4": 16.0, "znver5": 20.0, "sapphirerapids": 20.0})
    return int(run(directory, [exe, "ir" if cc == CLANG else "asm", *objects]))


def matrix(ctx, cc):
    params = ctx.parameters
    base = ctx.out_dir / "build" / cc
    exe = build_checker(base, cc)
    counts = []
    budgets = params["codegen_budgets"][cc]
    failures = []
    for cpu in params["x86_cpus"]:
        directory = base / cpu
        log = directory / "audit-error.log"
        log.unlink(missing_ok=True)
        try:
            counts.append(audit_cpu(directory, exe, cc, cpu, params))
        except (RuntimeError, ValueError) as error:
            log.write_text(str(error))
            failures.append(f"{cpu}: {str(error)[-300:]}")
    if failures:
        raise ValueError(f"{cc} audit failed: " + "; ".join(failures))
    metrics = dict(cpus=len(counts), probes_per_cpu=min(counts), contract_violations=0,
                   budgeted_probes=len(budgets), budget_violations=0)
    if cc == CLANG:
        metrics.update(branch_weights_checked=len(params["branch_weight_probes"]),
                       mca_cpus=len(params["mca_cpus"]))
    else:
        metrics.update(exception_artifacts=0)
    return metrics


def variants(directory, source, before, after):
    directory.mkdir(parents=True, exist_ok=True)
    text = (PROBES / source).read_text()
    if text.count(before) != 1:
        raise ValueError("mutation site changed")
    mutant = directory / source
    mutant.write_text(text.replace(before, after))
    return PROBES / source, mutant


def negative_div(ctx):
    directory = ctx.out_dir / "build/negative-div"
    name = "fast_divisor_u64_div_branchless"
    budget = ctx.parameters["codegen_budgets"][CLANG][name]
    results = []
    for source in variants(directory, "arithmetic_probes.cc", "return divisor.div_branchless(n);",
                           "return n / divisor.divisor();"):
        obj = directory / f"variant-{len(results)}.o"
        run(directory, [*compiler(CLANG), "-ffunction-sections", "-c", source, "-o", obj])
        results.append(opcode_errors(disassemble(directory, obj, name), budget))
    if results[0] or "div" not in results[1]:
        raise ValueError(f"division control failed: {results}")
    return dict(baseline_accepted=1, mutants_rejected=1, violation="codegen_forbidden_opcode_or_spill_caught")


def negative_weight(ctx):
    directory = ctx.out_dir / "build/negative-weight"
    results = []
    for source in variants(directory, "flow_probes.cc", "return branch_likely(", "return branch_unlikely("):
        ir = run(directory, [*compiler(CLANG), "-S", "-emit-llvm", source, "-o", "-"])
        results.append([direction(ir, name) for name in ctx.parameters["branch_weight_probes"]])
    if results != [[True, True], [False, True]]:
        raise ValueError(f"branch control failed: {results}")
    return dict(baseline_accepted=1, mutants_rejected=1, violation="ir_branch_weight_direction_caught")


if __name__ == "__main__":
    raise SystemExit(ledger.suite_main(SUITE, {
        SUITE + ".clang_5cpu_asm_ir": lambda ctx: matrix(ctx, CLANG),
        SUITE + ".gcc_5cpu_asm": lambda ctx: matrix(ctx, GCC),
        SUITE + ".cross_compiler_abi": cross,
        SUITE + ".aarch64_abi_ir": arm,
        SUITE + ".neg_injected_div_or_spill": negative_div,
        SUITE + ".neg_wrong_branch_weight": negative_weight,
    }))
