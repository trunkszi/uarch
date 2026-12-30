"""Compiler paths, native core selection, the vcpkg overlay and GCC sanitizer flags."""

import json
import re
import subprocess
from types import SimpleNamespace

import pytest

from cli import toolchains, verify_hooks
from cli.engine_contract import VerifyRequest
from cli.utils import PROJECT_ROOT


@pytest.mark.parametrize("name", toolchains.TOOLCHAINS)
def test_compilers_match_cmake_toolchains(name):
    text = (PROJECT_ROOT / f"cmake/toolchain/{name}.cmake").read_text()
    for language, compilers in (
        ("C", toolchains.C_COMPILERS),
        ("CXX", toolchains.COMPILERS),
    ):
        match = re.search(
            rf'set\(CMAKE_{language}_COMPILER "\$\{{_tc_root\}}/([^"]+)"\)', text
        )
        assert match and compilers[name] == match[1]


def test_musl_clang_uses_target_drivers():
    assert toolchains.COMPILERS["clang-musl"] == "bin/x86_64-unknown-linux-musl-clang++"
    assert toolchains.C_COMPILERS["clang-musl"] == "bin/x86_64-unknown-linux-musl-clang"


def test_musl_clang_probe_compiles_links_and_runs():
    root = toolchains.get_toolchain_root()
    if not (root / "clang-musl").is_dir():
        pytest.skip("the probe requires the clang-musl SDK")
    toolchains.check_toolchain("clang-musl", root)


@pytest.fixture
def verify_calls(monkeypatch, tmp_path):
    """Run the hook against a recorded verifier and return each argument list with its core."""
    monkeypatch.delenv("UARCH_PMU_CORE", raising=False)
    verifier = tmp_path / "uarch_verify"
    verifier.touch(mode=0o755)
    monkeypatch.setattr(
        verify_hooks, "ninja_executable_map", lambda _: {"uarch_verify": verifier}
    )

    def run(gate, core=5, extra_args=()):
        calls = []

        def run_command(command, *, cwd, env):
            assert command[0] == str(verifier)
            calls.append((command[1:], env.get("UARCH_PMU_CORE")))

        verify_hooks.uarch_verify_hook(
            VerifyRequest(
                tmp_path,
                tmp_path,
                "clang-glibc-debug",
                gate,
                no_build=True,
                core=core,
                extra_args=extra_args,
                out=SimpleNamespace(run_command=run_command),
            )
        )
        return calls

    return run


@pytest.mark.parametrize("gate", ["pmu", "tma", "pmu-gate"])
def test_pmu_gate_receives_requested_core(verify_calls, gate):
    assert verify_calls(gate, core=7) == [(["pmu-gate"], "7")]


def test_all_gate_receives_requested_core(verify_calls):
    arguments = ("--pmu-iterations", "10")
    assert verify_calls("all", core=0, extra_args=arguments) == [
        (["all", *arguments], "0")
    ]


def test_only_pmu_part_of_tier2_receives_core(verify_calls):
    assert verify_calls("tier2") == [(["pmu-gate"], "5"), (["gem5-gate"], None)]


@pytest.mark.parametrize("gate", ["tier1", "gem5", "asm"])
def test_static_and_simulated_gates_receive_no_core(verify_calls, gate):
    calls = verify_calls(gate)
    assert calls and all(core is None for _, core in calls)


def test_explicit_core_variable_wins(verify_calls, monkeypatch):
    monkeypatch.setenv("UARCH_PMU_CORE", "3")
    assert verify_calls("pmu") == [(["pmu-gate"], "3")]


def test_presets_use_personal_vcpkg_overlay():
    presets = json.loads((PROJECT_ROOT / "CMakePresets.json").read_text())
    overlays = {
        preset["name"]: preset["cacheVariables"]["VCPKG_OVERLAY_PORTS"]
        for preset in presets["configurePresets"]
        if "VCPKG_OVERLAY_PORTS" in preset["cacheVariables"]
    }
    assert overlays == dict.fromkeys(
        (
            f"{name}-base"
            for name in ("clang-glibc", "gcc-glibc", "clang-musl", "gcc-musl")
        ),
        "$penv{HOME}/.local/trunkszi/vcpkg",
    )


@pytest.mark.parametrize("enabled", [True, False])
@pytest.mark.parametrize("family", ["GNU", "Clang"])
def test_sanitizer_options_per_compiler(tmp_path, family, enabled):
    (tmp_path / "CMakeLists.txt").write_text(
        "\n".join(
            [
                "cmake_minimum_required(VERSION 3.30)",
                "project(sanitizer_probe LANGUAGES NONE)",
                f"set(UARCH_ENABLE_SANITIZERS {'ON' if enabled else 'OFF'})",
                f'set(CMAKE_CXX_COMPILER_ID "{family}")',
                f'include("{PROJECT_ROOT / "cmake/UarchSanitizers.cmake"}")',
                "add_executable(probe IMPORTED)",
                "function(target_compile_options target visibility)",
                '  file(WRITE "${CMAKE_BINARY_DIR}/compile" "${ARGN}")',
                "endfunction()",
                "function(target_link_options target visibility)",
                '  file(WRITE "${CMAKE_BINARY_DIR}/link" "${ARGN}")',
                "endfunction()",
                "uarch_enable_sanitizers(probe)",
            ]
        )
        + "\n"
    )
    build = tmp_path / "configure"
    subprocess.run(
        ["cmake", "-S", str(tmp_path), "-B", str(build)],
        check=True,
        capture_output=True,
        text=True,
    )
    if not enabled:
        assert not (build / "compile").exists() and not (build / "link").exists()
        return
    # GCC applies the options in order, so the exclusion must follow the group that it narrows.
    checks = ["-fsanitize=address,undefined"]
    if family == "GNU":
        checks.append("-fno-sanitize=vptr")
    checks.append("-fno-sanitize-recover=all")
    assert (build / "compile").read_text().split(";") == [
        *checks,
        "-fno-omit-frame-pointer",
    ]
    assert (build / "link").read_text().split(";") == checks
