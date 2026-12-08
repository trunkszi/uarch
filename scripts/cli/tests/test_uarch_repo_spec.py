import os
from dataclasses import replace

import pytest

from cli import toolchains, utils, verify_hooks
from cli.engine_contract import VerifyRequest
from cli.repo_spec import REPO_SPEC


@pytest.fixture(autouse=True)
def isolate_toolchain_environment(monkeypatch):
    for key in (
        "TOOLCHAIN_ROOT",
        "UARCH_TOOLCHAIN_ROOT",
        "CLANG_TIDY_BIN",
        "UARCH_CLANG_TIDY_BIN",
        "DO_BUILD_DIR",
    ):
        monkeypatch.delenv(key, raising=False)


def test_repository_policy(tmp_path, monkeypatch):
    assert REPO_SPEC.name == "uarch"
    assert REPO_SPEC.cmake_options == {
        "tests": "UARCH_BUILD_TESTS",
        "bench": "UARCH_BUILD_BENCHES",
        "tools": "UARCH_BUILD_TOOLS",
    }
    assert REPO_SPEC.sanitizer_cache_var == "UARCH_ENABLE_SANITIZERS"
    assert REPO_SPEC.toolchain_cache_var == "UARCH_TOOLCHAIN_NAME"
    assert not REPO_SPEC.supports_relwithdebinfo
    assert REPO_SPEC.format_roots == ("include", "src", "examples", "tests", "benches")
    assert REPO_SPEC.doc_default_paths == ("README.md", "README.zh-CN.md")
    assert REPO_SPEC.verify_hook is verify_hooks.uarch_verify_hook
    root = tmp_path / "sdk"
    monkeypatch.setenv("UARCH_TOOLCHAIN_ROOT", str(root))
    assert (
        toolchains.get_toolchain_root(REPO_SPEC.tool_env_overrides["toolchain_root"])
        == root
    )
    tidy = tmp_path / "clang-tidy"
    tidy.touch()
    tidy.chmod(0o755)
    monkeypatch.setenv("UARCH_CLANG_TIDY_BIN", str(tidy))
    assert utils.find_clang_tool("clang-tidy", REPO_SPEC) == str(tidy)
    entry = utils.PROJECT_ROOT / "uarch"
    assert entry.is_symlink() and os.readlink(entry) == "do"


class Output:
    def __init__(self):
        self.commands = []
        self.tables = []

    def run_command(self, command, **kwargs):
        self.commands.append(command)

    def table(self, title, columns, rows):
        self.tables.append((title, columns, rows))


@pytest.fixture
def request_and_calls(monkeypatch, tmp_path):
    out = Output()
    directory = tmp_path / "build/clang-glibc-debug"
    verifier = directory / "bin/uarch_verify"
    verifier.parent.mkdir(parents=True)
    verifier.touch()
    verifier.chmod(0o755)
    request = VerifyRequest(
        tmp_path, directory, directory.name, "tier1", out=out, jobs=5
    )
    configured, built = [], []
    monkeypatch.setattr(
        verify_hooks,
        "_ensure_configured",
        lambda *args, **kwargs: configured.append(kwargs) or directory,
    )
    monkeypatch.setattr(
        verify_hooks, "_build_targets", lambda *args: built.append(args)
    )
    monkeypatch.setattr(
        verify_hooks, "ninja_executable_map", lambda _: {"uarch_verify": verifier}
    )
    return request, configured, built


def test_tier1_configures_native_tools(request_and_calls):
    request, configured, built = request_and_calls
    result = verify_hooks.uarch_verify_hook(request)
    assert configured[0]["components"] == {"tools": True}
    assert built[0][4:6] == (["uarch_probes", "uarch_verify"], 5)
    assert [cmd[1] for cmd in request.out.commands] == [
        "lint",
        "abi-check",
        "asm-check",
        "mca-gate",
        "size-report",
    ]
    assert result.gate == "tier1"


def test_tier2_forwards_native_arguments(request_and_calls):
    request, _, _ = request_and_calls
    request = replace(
        request,
        gate="tier2",
        probes=("delegate_dispatch", "predicate_select"),
        extra_args=("--gem5-cpu", "zen5-o3"),
    )
    verify_hooks.uarch_verify_hook(request)
    assert [cmd[1] for cmd in request.out.commands] == ["pmu-gate", "gem5-gate"]
    assert request.out.commands[-1][2:] == [
        "--gem5-probe",
        "delegate_dispatch,predicate_select",
        "--gem5-cpu",
        "zen5-o3",
    ]


def test_no_build_reuses_existing_verifier(request_and_calls):
    request, configured, built = request_and_calls
    verify_hooks.uarch_verify_hook(replace(request, gate="symbols", no_build=True))
    assert not configured and not built
    assert request.out.commands[0][1] == "size-report"


def test_lists_and_rejects_invalid_gates(request_and_calls):
    request, configured, built = request_and_calls
    verify_hooks.uarch_verify_hook(replace(request, list_only=True))
    assert request.out.tables and not configured and not built
    with pytest.raises(ValueError, match="Unknown") as error:
        verify_hooks.uarch_verify_hook(replace(request, gate="unknown"))
    assert ", ".join(sorted(verify_hooks._GATES)) in str(error.value)


def test_external_cache_enables_native_tools(request_and_calls, monkeypatch):
    request, configured, built = request_and_calls
    monkeypatch.setenv("DO_BUILD_DIR", str(request.build_dir))
    cache = request.build_dir / "CMakeCache.txt"
    cache.write_text("UARCH_BUILD_TOOLS:BOOL=OFF\n")
    verify_hooks.uarch_verify_hook(replace(request, gate="abi"))

    assert configured[0]["build_dir"] == request.build_dir
    assert request.out.commands[0] == [
        "cmake",
        "-S",
        str(request.project_root),
        "-B",
        str(request.build_dir),
        "-DUARCH_BUILD_TOOLS=ON",
    ]
    assert built[0][4] == ["uarch_probes", "uarch_verify"]


def test_no_build_rejects_missing_verifier(request_and_calls, monkeypatch):
    request, configured, built = request_and_calls
    monkeypatch.setattr(verify_hooks, "ninja_executable_map", lambda _: {})
    with pytest.raises(ValueError, match="No executable uarch_verify"):
        verify_hooks.uarch_verify_hook(replace(request, no_build=True))
    assert not configured and not built
