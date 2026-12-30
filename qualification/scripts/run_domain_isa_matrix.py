"""Execution-domain proofs and live observations of the domain_isa_matrix suite."""
import json
import os
import subprocess
import sys

import ledger

SUITE = "domain_isa_matrix"
RUN_TIMEOUT = 600


def observe(ctx, command, cpus=None):
    """Run one driver command, optionally pinned to CPUs, and return its JSON and whether it found no failure."""
    driver = ledger.build("clang-release", "domain_driver") / "bin/domain_driver"
    pinned = ["taskset", "--cpu-list", cpus] if cpus else []
    run = subprocess.run([*pinned, str(driver), command], cwd=ctx.out_dir, env=ledger.clean_env(), timeout=RUN_TIMEOUT,
                         stdin=subprocess.DEVNULL, capture_output=True, text=True, check=False)
    name = command.strip("-") + (f"-{cpus.replace(',', '_')}" if cpus else "")
    ledger.write_text(ctx.out_dir / f"{name}.log", run.stdout + run.stderr)
    if run.returncode not in (0, 1) or not run.stdout.strip():
        raise RuntimeError(f"{command} stopped with exit code {run.returncode}: {run.stderr.strip()}")
    return json.loads(run.stdout.splitlines()[-1]), run.returncode == 0


def counted_case(command, errors):
    """A case whose driver command already prints the metrics. The exit code must agree with the error count."""

    def run(ctx):
        metrics, clean = observe(ctx, command)
        if clean != (metrics[errors] == 0):
            raise RuntimeError(f"{command}: the exit code contradicts {metrics[errors]} {errors}")
        return metrics

    return run


def expected_evidence(cpus):
    """The strongest evidence that this host offers. The CPUID devices need a kernel module and read permission."""
    numbers = cpus.split(",")
    if len(numbers) == 1:
        return "DirectSingleton"
    readable = all(os.access(f"/dev/cpu/{number}/cpuid", os.R_OK) for number in numbers)
    return "PerCpuCpuidDevice" if readable else "ProcCpuinfoCrossChecked"


def live_case(ctx):
    evidence, unverified, failures = {}, 0, 0
    for cpus in ctx.parameters["live_cpu_lists"]:
        domain, clean = observe(ctx, "--live-affinity", cpus)
        evidence[cpus] = domain["evidence"]
        unverified += domain["degraded"] or domain["evidence"] == "UnverifiedFallback"
        failures += (not clean or domain["cpus"] != len(cpus.split(",")) or domain["evidence"] != expected_evidence(cpus))
    return {"domains": len(evidence), "unverified_domains": unverified, "failures": failures, "evidence": evidence}


def control_case(ctx):
    result, clean = observe(ctx, "--neg-unverified")
    caught = clean and result["baseline_accepted"] == 1 and result["mutants_rejected"] == result["mutants"]
    return {**result, "violation": "unverified_domain_rejected" if caught else "unverified_domain_accepted"}


CASES = {
    "cpuinfo_and_domain_fsm": counted_case("--cpuinfo-fsm", "failures"),
    "wide_quirks_truth_table": counted_case("--wide-quirks", "mismatches"),
    "live_host_affinity": live_case,
    "aarch64_hwcap_policy": counted_case("--aarch64-hwcap", "mismatches"),
    "neg_unverified_domain_mint": control_case,
}

if __name__ == "__main__":
    sys.exit(ledger.suite_main(SUITE, {f"{SUITE}.{name}": function for name, function in CASES.items()}))
