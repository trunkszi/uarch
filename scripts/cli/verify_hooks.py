"""Bridge the shared CLI to the native verification gates."""

import os

from .cmd_build import _CMAKE_TRUE, _build_targets, _ensure_configured
from .engine_contract import VerifyGateResult, VerifyRequest, load_repo_spec
from .utils import (
    _read_cmake_cache_value,
    ninja_executable_map,
    prepare_build_environment,
    runtime_execution_context,
)

_TARGETS = ("uarch_probes", "uarch_verify")
_TIER1 = ("lint", "abi-check", "asm-check", "mca-gate", "size-report")
_TIER2 = ("pmu-gate", "gem5-gate")
_GATES = {
    "all": ("all",),
    "tier1": _TIER1,
    "tier2": _TIER2,
    **{gate: (gate,) for gate in _TIER1 + _TIER2},
    "abi": ("abi-check",),
    "asm": ("asm-check",),
    "mca": ("mca-gate",),
    "size": ("size-report",),
    "symbols": ("size-report",),
    "pmu": ("pmu-gate",),
    "tma": ("pmu-gate",),
    "gem5": ("gem5-gate",),
    "o3": ("gem5-gate",),
}


def uarch_verify_hook(request: VerifyRequest) -> VerifyGateResult:
    """Build the native audit targets and dispatch the selected gates."""
    gates = _GATES.get(request.gate)
    if gates is None:
        choices = ", ".join(sorted(_GATES))
        raise ValueError(
            f"Unknown uarch verification gate {request.gate!r}. Choose from {choices}"
        )
    if request.suite or set(request.targets) - set(_TARGETS):
        raise ValueError("Select native verification targets with -t or --all")
    if request.probes and not {"gem5-gate", "all"}.intersection(gates):
        raise ValueError("--probe selects gem5 probes")
    directory = request.build_dir
    if request.list_only:
        request.out.table(
            "Verification gates",
            ["Gate", "Native checks"],
            [(name, ", ".join(native)) for name, native in sorted(_GATES.items())],
        )
        return VerifyGateResult(request.gate, request.preset, str(directory))

    spec = load_repo_spec()
    if not request.no_build:
        external = (
            directory != request.project_root / "build" / request.preset
            or os.environ.get("DO_BUILD_DIR")
        )
        directory = _ensure_configured(
            request.preset,
            request.out,
            spec,
            build_dir=directory if external else None,
            components={"tools": True},
        )
        cache = directory / "CMakeCache.txt"
        variable = spec.cmake_options["tools"]
        if (
            external
            and (_read_cmake_cache_value(cache, variable) or "").upper()
            not in _CMAKE_TRUE
        ):
            # Reused external caches bypass the engine's component reconfiguration.
            request.out.run_command(
                [
                    "cmake",
                    "-S",
                    str(request.project_root),
                    "-B",
                    str(directory),
                    f"-D{variable}=ON",
                ],
                cwd=request.project_root,
                env=prepare_build_environment(directory, spec, request.preset),
            )
        _build_targets(
            directory,
            request.out,
            spec,
            request.preset,
            list(_TARGETS),
            request.jobs,
            request.verbose,
        )

    verifier = ninja_executable_map(directory).get("uarch_verify")
    if verifier is None or not verifier.is_file() or not os.access(verifier, os.X_OK):
        raise ValueError(
            f"No executable uarch_verify in {directory}; build the native tools first"
        )
    with runtime_execution_context(directory, spec) as env:
        for gate in gates:
            command = [str(verifier), gate]
            gate_env = env
            if gate in {"pmu-gate", "all"}:
                gate_env = {"UARCH_PMU_CORE": str(request.core), **env}
            if request.probes and gate in {"gem5-gate", "all"}:
                command.extend(("--gem5-probe", ",".join(request.probes)))
            command.extend(request.extra_args)
            request.out.run_command(command, cwd=request.project_root, env=gate_env)
    return VerifyGateResult(
        request.gate,
        request.preset,
        str(directory),
        (str(verifier),),
        {"native_gates": gates},
    )
