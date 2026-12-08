"""CMake, SDK, native probe and consumer compatibility contracts."""

import json
import os
import re
import subprocess
from pathlib import Path

import pytest

from cli.utils import PROJECT_ROOT


@pytest.fixture(autouse=True)
def isolate_toolchain_environment(monkeypatch):
    for key in ("TOOLCHAIN_ROOT", "UARCH_TOOLCHAIN_ROOT", "CLANG_TIDY_BIN"):
        monkeypatch.delenv(key, raising=False)


def test_clang_glibc_cfg_is_relocatable(tmp_path):
    sdk = tmp_path / "toolchains" / "clang-glibc"
    (sdk / "bin").mkdir(parents=True)
    (sdk / "bin" / "clang++").write_text("")
    module = PROJECT_ROOT / "cmake" / "UarchToolchain.cmake"
    root = tmp_path / "toolchains"
    script = tmp_path / "provision.cmake"
    script.write_text(
        "\n".join(
            [
                "cmake_minimum_required(VERSION 3.30)",
                f'set(UARCH_TOOLCHAIN_ROOT "{root}" CACHE PATH "" FORCE)',
                'set(UARCH_AUTO_DOWNLOAD_TOOLCHAIN OFF CACHE BOOL "" FORCE)',
                'set(UARCH_TOOLCHAIN_DISTRO "ubuntu22" CACHE STRING "" FORCE)',
                f'include("{module}")',
                '_uarch_provision_sdk("clang-glibc" "ubuntu22")',
            ]
        )
        + "\n"
    )
    (sdk / "bin").chmod(0o555)
    sdk.chmod(0o555)
    subprocess.run(
        ["cmake", "-P", str(script)], check=True, capture_output=True, text=True
    )
    assert (sdk / "bin").stat().st_mode & 0o200 != 0
    assert (sdk / "bin" / "clang++.cfg").exists()
    assert (sdk / "bin" / "clang.cfg").exists()
    cxx = (sdk / "bin" / "clang++.cfg").read_text()
    cc = (sdk / "bin" / "clang.cfg").read_text()
    assert cxx == (
        "--sysroot=<CFGDIR>/../x86_64-unknown-linux-gnu/sysroot\n"
        "--gcc-toolchain=<CFGDIR>/..\n"
        "-stdlib=libc++\n"
        "-Wl,-rpath,<CFGDIR>/../x86_64-unknown-linux-gnu/sysroot/usr/lib\n"
        "-Wl,-rpath,<CFGDIR>/../lib/x86_64-unknown-linux-gnu\n"
    )
    assert cc == (
        "--sysroot=<CFGDIR>/../x86_64-unknown-linux-gnu/sysroot\n"
        "--gcc-toolchain=<CFGDIR>/..\n"
    )
    assert all(
        line.startswith(
            (
                "-stdlib",
                "-Wl,-rpath,<CFGDIR>",
                "--sysroot=<CFGDIR>",
                "--gcc-toolchain=<CFGDIR>",
            )
        )
        for line in (cxx + cc).splitlines()
    )
    (sdk / "bin" / "clang++.cfg").write_text("keep-existing\n")
    subprocess.run(
        ["cmake", "-P", str(script)], check=True, capture_output=True, text=True
    )
    assert (sdk / "bin" / "clang++.cfg").read_text() == "keep-existing\n"
    assert (sdk / "bin" / "clang.cfg").read_text() == cc


def test_no_clapp_fails_offline(tmp_path):
    if os.environ.get("UARCH_CLI_ONLY") == "true":
        pytest.skip("compiler configuration is covered by the C++ CI job")
    compiler = Path.home() / ".local/toolchain/clang-glibc/bin/clang++"
    if not compiler.is_file():
        pytest.skip("dependency check requires the configured SDK")
    command = [
        "cmake",
        "-S",
        str(PROJECT_ROOT),
        "-B",
        str(tmp_path / "build"),
        "-G",
        "Ninja",
        f"-DCMAKE_CXX_COMPILER={compiler}",
        "-DVCPKG_MANIFEST_MODE=OFF",
        "-DUARCH_BUILD_TESTS=OFF",
        "-DUARCH_BUILD_EXAMPLES=OFF",
        "-DUARCH_BUILD_TOOLS=ON",
        "-DUARCH_AUTO_DOWNLOAD_TOOLCHAIN=OFF",
        "-DCMAKE_DISABLE_FIND_PACKAGE_clapp=TRUE",
        f"-DUARCH_LLVM_TOOLS_DIR={compiler.parent}",
    ]
    result = subprocess.run(command, text=True, capture_output=True, check=False)
    assert result.returncode != 0
    assert "clapp" in result.stderr and "REQUIRED" in result.stderr


@pytest.mark.parametrize("custom_root", [None, "/srv/sdk"])
def test_chainload_compiler(monkeypatch, tmp_path, custom_root):
    from cli import preset
    from cli.repo_spec import REPO_SPEC

    monkeypatch.setattr(preset, "PROJECT_ROOT", tmp_path)
    monkeypatch.setenv("HOME", "/srv/builder")
    for key in ("TOOLCHAIN_ROOT", "UARCH_TOOLCHAIN_ROOT", "CLANG_TIDY_BIN"):
        monkeypatch.delenv(key, raising=False)
    if custom_root:
        monkeypatch.setenv("TOOLCHAIN_ROOT", custom_root)
    (tmp_path / "CMakePresets.json").write_text(
        json.dumps(
            {
                "configurePresets": [
                    {
                        "name": "base",
                        "cacheVariables": {
                            "VCPKG_CHAINLOAD_TOOLCHAIN_FILE": "${sourceDir}/clang-glibc.cmake"
                        },
                    },
                    {"name": "child", "inherits": "base"},
                ]
            }
        )
    )
    expected = custom_root or "/srv/builder/.local/toolchain"
    assert (
        preset.get_expected_cxx_compiler("child", REPO_SPEC)
        == expected + "/clang-glibc/bin/clang++"
    )


def test_preset_keeps_explicit_compiler_command(monkeypatch, tmp_path):
    from cli import preset
    from cli.repo_spec import REPO_SPEC

    monkeypatch.setattr(preset, "PROJECT_ROOT", tmp_path)
    (tmp_path / "CMakePresets.json").write_text(
        json.dumps(
            {
                "configurePresets": [
                    {
                        "name": "native",
                        "cacheVariables": {"CMAKE_CXX_COMPILER": "clang++"},
                    },
                ]
            }
        )
    )
    assert preset.get_expected_cxx_compiler("native", REPO_SPEC) == "clang++"


@pytest.mark.parametrize(
    "name,width,rob,lq,l1d",
    [
        ("zen4-o3", 6, 320, 72, "32kB"),
        ("zen5-o3", 8, 448, 96, "48kB"),
        ("sapphirerapids-o3", 6, 512, 128, "48kB"),
        ("neoverse-v2-o3", 6, 320, 84, "64kB"),
    ],
)
def test_gem5_profiles(name, width, rob, lq, l1d):
    import subprocess
    import sys

    script = Path(__file__).resolve().parents[2] / "gem5" / "o3_sim.py"
    result = subprocess.run(
        [sys.executable, str(script), "--dump-profile-json", name],
        capture_output=True,
        text=True,
        check=True,
    )
    profile = json.loads(result.stdout)
    assert (
        profile["slot_width"]
        == profile["rename_width"]
        == profile["dispatch_width"]
        == width
    )
    assert profile["int_alu_count"] == width
    assert profile["int_mult_count"] == 2
    assert (profile["rob"], profile["lq"], profile["l1d"]) == (rob, lq, l1d)
    assert profile["branch_predictor"] == "TournamentBP"
    assert profile["clock"] == "2GHz"
    assert profile["memory_latency"] == "50ns"
    assert profile["physical_vector_regs"] == profile["physical_cc_regs"] == 768
    units = {unit["name"]: unit for unit in profile["functional_units"]}
    assert {
        name: units[name]["count"] for name in ("ReadPort", "WritePort", "RdWrPort")
    } == {
        "ReadPort": 2,
        "WritePort": 2,
        "RdWrPort": 4,
    }
    assert units["IntMultDiv"]["operations"][0]["opLat"] == 3
    assert profile["l1_tag_latency"] == profile["l1_data_latency"] == 2
    alias = subprocess.run(
        [sys.executable, str(script), "--profile", name, "--dump-profile-json"],
        capture_output=True,
        text=True,
        check=True,
    )
    assert json.loads(alias.stdout) == profile


@pytest.mark.parametrize(
    "family,triple",
    [
        ("Clang", "x86_64-pc-linux-gnu"),
        ("GNU", "x86_64-linux-gnu"),
        ("Clang", "x86_64-unknown-linux-musl"),
        ("GNU", "x86_64-unknown-linux-musl"),
    ],
)
def test_runtime_loader_uses_target_triple_and_caches_per_compiler(
    tmp_path, family, triple
):
    musl = tmp_path / "ld-musl-x86_64.so.1"
    glibc = tmp_path / "ld-linux-x86-64.so.2"
    musl.touch()
    glibc.touch()
    triples = [
        triple,
        "x86_64-linux-gnu" if "musl" in triple else "x86_64-unknown-linux-musl",
    ]
    compilers = []
    for index, target in enumerate(triples):
        compiler = tmp_path / f"compiler-{index}"
        compiler.write_text(
            "#!/usr/bin/env python3\nimport sys\nfrom pathlib import Path\n"
            "with Path(__file__).with_suffix('.log').open('a') as log: log.write(sys.argv[1] + '\\n')\n"
            f"answers = {{'-dumpmachine': {target!r}, "
            f"'-print-file-name=ld-musl-x86_64.so.1': {str(musl)!r}, "
            f"'-print-file-name=ld-linux-x86-64.so.2': {str(glibc)!r}}}\n"
            "print(answers[sys.argv[1]])\n"
        )
        compiler.chmod(0o755)
        compilers.append(compiler)
    # Imported targets exercise configuration properties without compiling a fixture project.
    setup = [
        "cmake_minimum_required(VERSION 3.30)",
        "project(runtime_probe LANGUAGES NONE)",
        "function(target_link_libraries)",
        "endfunction()",
        "function(target_link_options target visibility)",
        '  set_property(TARGET "${target}" APPEND PROPERTY LINK_OPTIONS "${ARGN}")',
        "endfunction()",
        "function(uarch_enable_warnings)",
        "endfunction()",
        "function(uarch_enable_sanitizers)",
        "endfunction()",
        f'include("{PROJECT_ROOT / "cmake" / "UarchTargets.cmake"}")',
        f'set(CMAKE_CXX_COMPILER_ID "{family}")',
        'set(CMAKE_CXX_IMPLICIT_LINK_DIRECTORIES "/sdk/runtime;/sdk/sysroot/usr/lib")',
    ]
    for index, compiler in enumerate(compilers):
        setup.append(f'set(CMAKE_CXX_COMPILER "{compiler}")')
        for suffix, configure in (
            ("first", "uarch_configure_internal"),
            ("second", "uarch_configure_runtime"),
        ):
            name = f"probe_{index}_{suffix}"
            setup.extend(
                [
                    f"add_executable({name} IMPORTED)",
                    f"{configure}({name})",
                    f"get_target_property(options {name} LINK_OPTIONS)",
                    f"get_target_property(rpath {name} BUILD_RPATH)",
                    f'file(WRITE "{tmp_path / name}" "${{options}}\\n${{rpath}}\\n")',
                ]
            )
    (tmp_path / "CMakeLists.txt").write_text("\n".join(setup) + "\n")
    subprocess.run(
        ["cmake", "-S", str(tmp_path), "-B", str(tmp_path / "configure")],
        check=True,
        capture_output=True,
        text=True,
    )
    for index, target in enumerate(triples):
        is_musl = "musl" in target
        loader = musl if is_musl else glibc
        expected_options = (
            f"LINKER:--dynamic-linker,{loader}"
            if is_musl or family == "Clang"
            else "options-NOTFOUND"
        )
        expected_rpath = (
            "/sdk/runtime;/sdk/sysroot/usr/lib"
            if is_musl or family == "Clang"
            else "/sdk/runtime"
        )
        for suffix in ("first", "second"):
            assert (tmp_path / f"probe_{index}_{suffix}").read_text().splitlines() == [
                expected_options,
                expected_rpath,
            ]
        expected_queries = ["-dumpmachine"]
        if is_musl or family == "Clang":
            expected_queries.append(f"-print-file-name={loader.name}")
        assert (
            compilers[index].with_suffix(".log").read_text().splitlines()
            == expected_queries
        )


@pytest.mark.parametrize(
    "cache_type,executable,present",
    [
        ("FILEPATH", True, True),
        ("STRING", True, True),
        ("UNINITIALIZED", True, True),
        ("STRING", False, True),
        ("STRING", True, False),
    ],
)
def test_ci_consumer_compiler_discovery(tmp_path, cache_type, executable, present):
    workflow = (PROJECT_ROOT / ".github/workflows/ci.yml").read_text()
    block = re.search(
        r"^          compiler=.*?\n(?=          cmake -S)",
        workflow,
        re.MULTILINE | re.DOTALL,
    )
    assert block
    compiler = tmp_path / "compiler"
    compiler.write_text("#!/bin/sh\nexit 0\n")
    compiler.chmod(0o755 if executable else 0o644)
    build = tmp_path / "build" / "fixture"
    build.mkdir(parents=True)
    (build / "CMakeCache.txt").write_text(
        f"CMAKE_CXX_COMPILER:{cache_type}={compiler}\n" if present else ""
    )
    result = subprocess.run(
        ["sh", "-eu", "-c", "preset=fixture\n" + block[0] + 'printf "%s" "$compiler"'],
        cwd=tmp_path,
        capture_output=True,
        text=True,
        check=False,
    )
    if executable and present:
        assert result.returncode == 0, result.stderr
        assert result.stdout == str(compiler)
    else:
        assert result.returncode != 0


@pytest.mark.parametrize("setting", [None, "ON", "OFF", ""])
def test_installed_config_defaults_module_scanning_without_overriding_caller(
    tmp_path, setting
):
    package = tmp_path / "package"
    package.mkdir()
    (package / "UarchReflection.cmake").write_text(
        "function(uarch_detect_reflection)\nendfunction()\n"
    )
    (package / "UarchRuntime.cmake").write_text(
        (PROJECT_ROOT / "cmake/UarchRuntime.cmake").read_text()
    )
    (package / "uarch-targets.cmake").write_text(
        "add_library(uarch::primitives INTERFACE IMPORTED)\n"
        "add_library(uarch::detect INTERFACE IMPORTED)\n"
    )
    expected = "OFF" if setting is None else setting
    lines = [
        "cmake_minimum_required(VERSION 3.30)",
        "project(package_scan LANGUAGES NONE)",
        "include(CMakePackageConfigHelpers)",
        f'configure_package_config_file("{PROJECT_ROOT / "cmake/uarch-config.cmake.in"}"',
        f'  "{package / "uarch-config.cmake"}" INSTALL_DESTINATION lib/cmake/uarch)',
    ]
    if setting is not None:
        lines.append(f'set(CMAKE_CXX_SCAN_FOR_MODULES "{setting}")')
    lines.extend(
        [
            f'find_package(uarch CONFIG REQUIRED PATHS "{package}" NO_DEFAULT_PATH)',
            f'if(NOT DEFINED CMAKE_CXX_SCAN_FOR_MODULES OR NOT "${{CMAKE_CXX_SCAN_FOR_MODULES}}" STREQUAL "{expected}")',
            '  message(FATAL_ERROR "Unexpected module scanning setting: ${CMAKE_CXX_SCAN_FOR_MODULES}")',
            "endif()",
            "if(NOT TARGET uarch::freestanding)",
            '  message(FATAL_ERROR "uarch::freestanding alias missing")',
            "endif()",
        ]
    )
    (tmp_path / "CMakeLists.txt").write_text("\n".join(lines) + "\n")
    subprocess.run(
        ["cmake", "-S", str(tmp_path), "-B", str(tmp_path / "configure")],
        check=True,
        capture_output=True,
        text=True,
    )


def test_package_exports_primitives_and_links_detect_by_default(tmp_path):
    root, cmake = PROJECT_ROOT, (PROJECT_ROOT / "CMakeLists.txt").read_text()
    targets = (root / "cmake/UarchTargets.cmake").read_text()
    ci = (root / ".github/workflows/ci.yml").read_text()
    assert (
        "uarch_primitives uarch EXPORT" in cmake and "cmake/UarchRuntime.cmake" in cmake
    )
    assert "target_link_libraries(uarch INTERFACE uarch::detect)" in cmake
    assert "PRIMITIVES_ONLY" in targets and "PRIVATE uarch::primitives" in targets
    tools = (root / "src/tools/CMakeLists.txt").read_text()
    assert "uarch_gem5_probe NO_SANITIZERS PRIMITIVES_ONLY" in tools
    assert "uarch::detect" not in (root / "examples/CMakeLists.txt").read_text()
    assert "target_link_libraries(consumer PRIVATE uarch::uarch)" in ci
    assert "PRIVATE uarch::freestanding" in ci and "uarch::detect::detect()" in ci
    freestanding = re.search(
        r'cat > "\$\{consumer\}/freestanding.cc"[^\n]*\n(.*?)          EOF',
        ci,
        re.DOTALL,
    )
    assert freestanding and "#include <uarch/primitives.hpp>" in freestanding[1]
    assert "uarch_configure_runtime(consumer)" in ci
    assert "uarch_configure_runtime(freestanding_consumer)" in ci
    out = tmp_path / "graph.txt"
    script = "\n".join(
        [
            "cmake_minimum_required(VERSION 3.30)\nproject(facade_graph LANGUAGES NONE)",
            f'include("{root / "cmake/UarchTargets.cmake"}")\nuarch_create_libraries()',
            "add_library(uarch_detect INTERFACE)\nadd_library(uarch::detect ALIAS uarch_detect)",
            "target_link_libraries(uarch INTERFACE uarch::detect)",
            "get_target_property(free uarch::freestanding ALIASED_TARGET)",
            "get_target_property(prim uarch_primitives INTERFACE_LINK_LIBRARIES)",
            "get_target_property(facade uarch INTERFACE_LINK_LIBRARIES)",
            f'file(WRITE "{out}" "${{free}}\\n${{prim}}\\n${{facade}}\\n")',
        ]
    )
    (tmp_path / "CMakeLists.txt").write_text(script + "\n")
    subprocess.run(
        ["cmake", "-S", str(tmp_path), "-B", str(tmp_path / "configure")],
        check=True,
        capture_output=True,
        text=True,
    )
    assert out.read_text().splitlines() == [
        "uarch_primitives",
        "uarch::arch",
        "uarch::primitives;uarch::detect",
    ]
