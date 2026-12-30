# Reproducing the qualification runs

Run these commands from the repository root. The [measurement ledger](RESULTS.md) describes one host and two runs. Use a fresh output directory for each attempt to keep raw evidence separate.

## Prepare a quiet Linux host

- Use a physical x86-64 Zen 4 or Zen 5 machine with working PMU access, at least two available physical cores and idle SMT siblings. Keep unrelated builds and benchmarks off the host. Check that perf can record cache-to-cache events and that AMD uProf can access its counters.
- Install Python 3, pytest, CMake 4 or newer, Ninja, ccache, vcpkg and the project's C++26 reflection toolchains. Set `TOOLCHAIN_ROOT` to the directory containing `clang-glibc` (Clang 21 with P2996) and `gcc-glibc` (GCC 16.2). Configure `VCPKG_OVERLAY_PORTS` for the project dependencies.
- Provide LLVM 21 tools (llvm-mca, llvm-nm, llvm-objdump, llvm-readobj and llvm-size), clang-tidy-23 and system libc++ headers under `/usr/include/c++/v1`. Include libFuzzer, ASan, UBSan and TSan runtimes.
- Provide taskset, kernel-compatible perf with c2c, AMDuProfCLI, AMDuProfPcm and an x86 gem5.opt with O3 support. The tools must be executable by the user running the suite.
- Install Cargo and rustc. Set `UARCH_RS_DIR` to a clean uarch-rs checkout at `68cf8b431c2cca2a3be2ae2092fdd25344978644`. The comparison builds the pinned reference's own guest.
- Allow the runner to open `/run/lock/uarch-qual.lock`. Keep the same user and environment throughout the run.

Check the tool inventory and frozen specifications before measuring. The offline tests exercise the runner and its failure paths without collecting hardware counters.

```sh
unset LD_PRELOAD QUAL_LOCK_HELD
export CMAKE_BUILD_PARALLEL_LEVEL=3
python3 qualification/scripts/prepare_host.py --check --json
(cd qualification/spec && sha256sum -c SHA256SUMS)
pytest -q qualification/scripts/test_foundation.py qualification/scripts/test_codegen_contract.py \
  qualification/scripts/test_formal_domain.py qualification/scripts/test_hardware_parity.py
```

## Run all six suites

Quick mode uses shorter fuzz budgets and fewer simulation profiles. Run it first.

```sh
python3 qualification/scripts/run.py --suite all --mode quick --strict-tools --out-dir qualification/out/w3-quick
```

Run full mode after the quick command exits successfully.

```sh
python3 qualification/scripts/run.py --suite all --mode full --strict-tools --out-dir qualification/out/w3-full
```

The runner takes an exclusive host lock and executes suites in order. Child processes inherit the lock protocol. Leave `QUAL_LOCK_HELD` unset when starting a run. Builds use three jobs and cap vcpkg concurrency at three. Each suite has a two-hour quick or eight-hour full deadline including cold builds. Each of the five fuzzers has a 1024 MiB RSS limit and an 8-second quick or 60-second full time budget.

## Repeat a single suite

Replace the suite name and use a distinct output directory for each run.

```sh
python3 qualification/scripts/run.py --suite coherence_c2c_tma --mode full --strict-tools --out-dir qualification/out/repeat
```

| Suite | Evidence |
| --- | --- |
| `abi_codegen_matrix` | ABI lowering, instruction selection and throughput budgets |
| `compile_contract` | Expected compilation failures and header diagnostics |
| `formal_fuzz_san` | Differential oracles, fuzzing and sanitizers |
| `domain_isa_matrix` | Processor evidence and ISA dispatch |
| `coherence_c2c_tma` | Cache-line sharing, pipeline slots and latency |
| `gem5_o3_and_parity` | Three-point O3 simulation and cross-language comparison |

## Inspect the evidence

The output directory contains `host.json`, a cumulative `results.jsonl` rewritten after each suite and a subdirectory per suite. Keep the raw logs with the ledger. A partial file after interruption does not establish completion. Check the final exit status and all seven negative controls. Each control must produce `NEG_CAUGHT` with its specified violation.

| Exit | Meaning |
| --- | --- |
| 0 | Every requested suite reconciled successfully |
| 1 | A case, suite process or reconciliation check failed |
| 2 | Invalid invocation, unusable specification or missing strict prerequisite |

The last suite writes `cpp/measurements.json`, `parity.md` and `parity.json`. To repeat just the comparison, keep the full run's C++ guest and measurements in place. This command builds the reference, repeats its simulations and collects fresh native cycle samples. Use the original parity files to audit the original run.

```sh
mkdir -p qualification/out/comparison
python3 qualification/scripts/compare_cross_lang.py \
  --cpp qualification/out/w3-full/gem5_o3_and_parity/cpp \
  --rust "$UARCH_RS_DIR" --out qualification/out/comparison/parity.md \
  --json-out qualification/out/comparison/parity.json
```

Only shared runtime probes have paired simulation and PMU data. A field marked `unsupported_in_pinned_reference` has no corresponding measurement in that reference. Never substitute zero for it.
