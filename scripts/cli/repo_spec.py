"""Build and verification policy for uarch."""

from .engine_contract import RepoSpec
from .verify_hooks import uarch_verify_hook

REPO_SPEC = RepoSpec(
    name="uarch",
    description="C++26 primitives for microarchitecture-aware systems.",
    cmake_options={
        "tests": "UARCH_BUILD_TESTS",
        "bench": "UARCH_BUILD_BENCHES",
        "tools": "UARCH_BUILD_TOOLS",
    },
    sanitizer_cache_var="UARCH_ENABLE_SANITIZERS",
    toolchain_cache_var="UARCH_TOOLCHAIN_NAME",
    supports_relwithdebinfo=False,
    tool_env_overrides={
        "clang-tidy": ("UARCH_CLANG_TIDY_BIN",),
        "clang-format": ("UARCH_CLANG_FORMAT_BIN",),
        "toolchain_root": ("UARCH_TOOLCHAIN_ROOT",),
    },
    format_roots=("include", "src", "examples", "tests", "benches"),
    doc_default_paths=("README.md", "README.zh-CN.md"),
    verify_hook=uarch_verify_hook,
)
