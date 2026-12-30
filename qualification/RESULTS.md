# Qualification results

Both strict runs completed with exit code 0. Each caught all seven negative controls. These measurements describe one quiet host. See the [reproduction guide](README.md) for commands and prerequisites.

## Inputs and provenance

- Base revision `3a2e3653570263123e0db43a1446e7ed5d6553ce`, measured C++26 tree `9116a91ddbd16ebd676f4f7b201f462c9824d765` and pinned uarch-rs revision `68cf8b431c2cca2a3be2ae2092fdd25344978644`.
- AMD RYZEN AI MAX+ 395 w/ Radeon 8060S, Linux 7.3.8-070308-generic. Both `out/w3-quick/platform.txt` and `out/w3-full/platform.txt` record the commit for that exact tree before the branch was squashed.
- The two run directories below are relative to this guide. Each contains host.json, results.jsonl and per-suite artifacts. The raw files are local and excluded from Git.

| Ledger | SHA-256 |
| --- | --- |
| `out/w3-quick/results.jsonl` | `dff937c41b4924a5744a638f30d85cbc0f4be51d15a1f27d5faa88af9cceefe7` |
| `out/w3-full/results.jsonl` | `7a2bbdb313688591436b49f2c6bfb53030d2d188b694fe475214b44869ea7a25` |

| Tool | Version from host.json |
| --- | --- |
| `AMDuProfCLI` | `AMDuProfCLI Version 5.3.521.0` |
| `AMDuProfPcm` | `AMDuProfPcm Version 5.3.521.0 (PUBLIC)` |
| `ccache` | `ccache version 4.9.1` |
| `clang-glibc` | `clang version 21.0.0 (https://github.com/bloomberg/clang-p2996 060be17654102019e14810c3f948ef85a490755f)` |
| `clang-tidy-23` | `Ubuntu LLVM version 23.0.0` |
| `cmake` | `cmake version 4.4.5` |
| `gcc-glibc` | `x86_64-unknown-linux-gnu-g++ (crosstool-NG UNKNOWN) 16.2.0` |
| `gem5.opt` | `gem5 version 26.0.0.0` |
| `libc++-headers` | `v1` |
| `llvm-mca` | `LLVM version 21.0.0` |
| `llvm-nm` | `LLVM version 21.0.0` |
| `llvm-objdump` | `LLVM version 21.0.0` |
| `llvm-readobj` | `LLVM version 21.0.0` |
| `llvm-size` | `LLVM version 21.0.0` |
| `ninja` | `1.13.2` |
| `perf` | `perf version 6.8.12` |
| `perf c2c` | `perf version 6.8.12` |
| `taskset` | `taskset from util-linux 2.39.3` |

| Frozen input | SHA-256 |
| --- | --- |
| `codegen_contract_matrix.json` | `9247aca741fcc708c7d2aa9442f78981c436b402a3ec9f0f577fa64c2a2ce8ba` |
| `formal_domain_matrix.json` | `de7c7ab7d18875fe5bacc6ff46e45972e45d81d19e9ab22d606bd347a1b8d278` |
| `hardware_parity_matrix.json` | `23f6b5f5ee9cf9ecc606b7838cb8beab0aa5cdb7c8ba3a6d73ad1142fa544731` |
| `result_schema.json` | `6f29e373bba425ce2846dd3010d795bc5b64e5c1a50a47df99616823a022f963` |

## Suite outcomes

Counts are PASS / NEG_CAUGHT / FAIL.

| Suite | Quick | Full |
| --- | --- | --- |
| `abi_codegen_matrix` | 4 / 2 / 0 | 4 / 2 / 0 |
| `compile_contract` | 4 / 1 / 0 | 4 / 1 / 0 |
| `formal_fuzz_san` | 9 / 1 / 0 | 9 / 1 / 0 |
| `domain_isa_matrix` | 4 / 1 / 0 | 4 / 1 / 0 |
| `coherence_c2c_tma` | 3 / 1 / 0 | 3 / 1 / 0 |
| `gem5_o3_and_parity` | 2 / 1 / 0 | 2 / 1 / 0 |
| Total | 26 / 7 / 0 | 26 / 7 / 0 |

| Control (both modes) | Observed violation |
| --- | --- |
| `neg_injected_div_or_spill` | `codegen_forbidden_opcode_or_spill_caught` |
| `neg_wrong_branch_weight` | `ir_branch_weight_direction_caught` |
| `neg_forged_token_or_padding_escape` | `compile_contract_rejection_caught` |
| `neg_oracle_or_ubsan_injected` | `oracle_or_ubsan_defect_caught` |
| `neg_unverified_domain_mint` | `unverified_domain_rejected` |
| `neg_branchy_select_and_64b_sharing` | `branch_miss_and_hitm_regression_caught` |
| `neg_gem5_checksum_or_branch_regression` | `gem5_oracle_or_branch_gate_caught` |

## Oracles, fuzzing and sanitizers

The random oracle checked 1000000 inputs in quick mode and 10000000 in full mode. Both reported zero mismatches.

The time budgets were 8 and 60 seconds per target. Each cell shows runs, actual seconds and the highest RSS sample in the corresponding formal_fuzz_san log (MiB). All targets reported zero crashes.

| Target | Quick | Full |
| --- | --- | --- |
| `fuzz_host_parsers` | 206415 / 9 / 460 | 1115833 / 61 / 463 |
| `fuzz_cpuid_policy` | 128728 / 9 / 419 | 914002 / 61 / 427 |
| `fuzz_fast_divisor` | 2830011 / 9 / 381 | 15245329 / 61 / 502 |
| `fuzz_bit_algebra` | 403418 / 9 / 194 | 883735 / 61 / 442 |
| `fuzz_container_text` | 199907 / 9 / 651 | 693159 / 61 / 662 |

| san clang asan ubsan | Quick | Full |
| --- | --- | --- |
| tests | 53 | 53 |
| failures | 0 | 0 |
| sanitizer reports | 0 | 0 |
| oracle inputs | 50000 | 500000 |

| san gcc asan ubsan | Quick | Full |
| --- | --- | --- |
| tests | 53 | 53 |
| failures | 0 | 0 |
| sanitizer reports | 0 | 0 |
| oracle inputs | 50000 | 500000 |

| san clang tsan | Quick | Full |
| --- | --- | --- |
| threads | 8 | 8 |
| entry points | 4 | 4 |
| data races | 0 | 0 |

## Cache-line sharing

HITM combines local and remote loads. The throughput ratio divides each layout by the packed 8-byte layout in the same run.

| Mode | Layout | HITM | Operations per second | Ratio |
| --- | --- | --- | --- | --- |
| Quick | `isolated_128` | 1 | 459203788.80345 | 2.855769979228142 |
| Quick | `cache_aligned_64` | 0 | 479222415.0639 | 2.98026501453468 |
| Quick | `packed_8` | 165 | 160798590.97320002 | 1.0 |
| Full | `isolated_128` | 2 | 462719047.59389997 | 2.797258011181003 |
| Full | `cache_aligned_64` | 1 | 479318430.53244996 | 2.8976056349647368 |
| Full | `packed_8` | 498 | 165418794.31370002 | 1.0 |

## Zen 5 pipeline slots

The three-point fits use synchronized counter deltas. The raw sum uses dispatched, front-end, back-end and SMT slots divided by eight times the raw cycle delta. Retiring uses the measured cycle delta. Bad speculation is the nonnegative difference between dispatched and retiring shares. The sum uses the raw dispatch share before the bad-speculation floor, so the displayed categories can add up to a different value. The quick select run had a slightly negative SMT counter delta. Both tables retain the measured shares without normalization.

Under `hardware_parity_matrix.json`, the gate uses each probe's median `slope_drift` across trials and retains the raw fits (full-run median and maximum for select, 0.029716709555646315 and 0.2099382072569438, and for division, 0.0017564459860311965 and 0.5547094365856264).

| Quick metric | `flow_select_register_cmp_u64` | `fast_divisor_u64_div_branchless` |
| --- | --- | --- |
| Cycles per operation | 5.00360921875 | 9.43319746875 |
| `tma_sum_percent` | 99.99879443441745 | 99.99876533311799 |
| Retiring (%) | 49.853396538271205 | 49.8011232584844 |
| Bad speculation (%) | 0.1341926470574677 | 0.0 |
| Frontend (%) | 49.398192708354955 | 0.02917344100510781 |
| Backend (%) | 0.6311951865214154 | 50.18850535009802 |
| SMT (%) | -0.018182645787588773 | 0.07678545482648641 |

| Full metric | `flow_select_register_cmp_u64` | `fast_divisor_u64_div_branchless` |
| --- | --- | --- |
| Cycles per operation | 5.0923083125 | 9.45529053125 |
| `tma_sum_percent` | 99.99822771103597 | 99.9982867582171 |
| Retiring (%) | 43.82917404903959 | 48.00198046837226 |
| Bad speculation (%) | 0.0 | 0.14984073482007432 |
| Frontend (%) | 51.92153541392562 | 0.9390153404837015 |
| Backend (%) | 2.4462015265731685 | 50.19250142657999 |
| SMT (%) | 2.024749937598223 | 0.7149487879610802 |

Separate method note. In the uarch_verify pmu-gate, `delegate_dispatch` calls indirectly through a register (about 5.0-5.2 cycles per operation). Calling through memory adds 1-2 cycles. This comparison describes the call sequence and is outside the two qualification ledgers.

## ABBA block timings

A/B compares Div with Legacy and Select with Branch. For each percentile, divide the two block-time statistics within each trial, then take the median across trials. P99 and P99.9 ratios are derived from the recorded measurements.

| Mode | Kernel | Median | P99 | P99.9 |
| --- | --- | --- | --- | --- |
| Quick | divisor | 0.2956014759748006 | 0.2894393307588077 | 0.292919317499 |
| Quick | select | 0.19897974289636564 | 0.19348939991392566 | 0.30056410840161324 |
| Full | divisor | 0.29463447876160426 | 0.33315745446937123 | 0.39844463812175945 |
| Full | select | 0.19886499160554322 | 0.21238093401148264 | 0.2826123969400463 |

## Three-point gem5 O3 measurements

Each profile ran the C++ guest at 512, 2560 and 4608 iterations. The ledger records the lowest R-squared and the largest slope drift. The table below gives full-run cycles per operation from gem5_o3_and_parity/cpp/measurements.json.

| Metric | Quick | Full |
| --- | --- | --- |
| profiles | 2 | 3 |
| probes | 12 | 12 |
| points | 3 | 3 |
| r squared | 0.9999999996895782 | 0.9999999961969834 |
| checksum mismatches | 0 | 0 |
| failed probes | 0 | 0 |
| branch mispredicts per op | 0 | 0 |
| slope drift | 6.103515625e-05 | 0.00021364912709076478 |
| rename slot sum percent | 100.0 | 100.0 |
| mem order violations | 0 | 0 |

| Probe | o3-w6-rob320 | o3-w8-rob448 | o3-w6-rob512 |
| --- | --- | --- | --- |
| `bitword_low_matches` | 16.00048828125 | 16.0 | 15.999755859375 |
| `bitword_high_matches` | 17.0 | 16.0 | 17.0 |
| `flow_select_register_u64` | 13.0 | 13.0 | 13.0 |
| `flow_select_u64` | 13.0 | 13.0 | 13.0 |
| `fast_divisor_u64_div` | 20.0 | 20.0 | 20.0 |
| `fast_divisor_u32_rem` | 24.99951171875 | 25.0 | 25.0 |
| `uarch_arch_scalar_gather` | 182.0 | 150.0 | 182.0 |
| `text_eq16` | 14.0 | 14.0 | 14.0 |
| `bits_all_of3` | 13.5 | 13.5 | 13.5 |
| `delegate_dispatch` | 13.0 | 13.0 | 13.0 |
| `flow_select_register_cmp_u64` | 13.0 | 13.0 | 13.0 |
| `fast_divisor_u64_div_branchless` | 25.999755859375 | 26.0 | 25.999755859375 |

## C++26 and Rust comparison

Both runs recorded 12 static pairs and six shared runtime pairs with zero missing required values and zero failed pairs. The following tables use the full run's gem5_o3_and_parity/parity.json. Each cell lists C++26 first and Rust second. Both guests retain their own input distributions and loop overhead. The comparison requires finite positive measurements and imposes no relative speed threshold.

### Static instruction counts and LLVM-MCA reciprocal throughput

| Probe | Instructions | znver4 | znver5 |
| --- | --- | --- | --- |
| `bitword_low_matches` | 4 / 4 | 1.0 / 1.0 | 1.0 / 1.0 |
| `bitword_high_matches` | 4 / 6 | 1.0 / 2.5 | 1.0 / 2.5 |
| `flow_select_register_u64` | 4 / 4 | 0.7 / 0.7 | 0.7 / 0.7 |
| `flow_select_register_cmp_u64` | 4 / 4 | 0.7 / 0.7 | 0.7 / 0.7 |
| `fast_divisor_u64_div` | 20 / 16 | 3.5 / 3.0 | 3.5 / 3.0 |
| `fast_divisor_u64_div_branchless` | 19 / 19 | 3.5 / 3.5 | 3.5 / 3.5 |
| `fast_divisor_u64_rem` | 23 / 22 | 4.0 / 4.0 | 4.0 / 4.0 |
| `fast_divisor_u64_pow2_rem` | 4 / 7 | 0.7 / 1.2 | 0.7 / 1.2 |
| `fast_divisor_u32_rem` | 6 / 5 | 4.0 / 4.0 | 4.0 / 4.0 |
| `x86_v3_gather` | 2 / 2 | 1.0 / 1.0 | 1.0 / 1.0 |
| `x86_v3_slow_pdep_gather` | 17 / 18 | 3.0 / 3.2 | 3.0 / 3.2 |
| `uarch_arch_scalar_gather` | 19 / 19 | 3.2 / 3.2 | 3.2 / 3.2 |

### Shared runtime cycles per operation

| Probe | Native PMU | o3-w6-rob320 | o3-w8-rob448 | o3-w6-rob512 |
| --- | --- | --- | --- | --- |
| `bitword_low_matches` | 6.505288 / 5.918536875 | 16.00048828125 / 15.0 | 16.0 / 13.0 | 15.999755859375 / 15.0 |
| `bitword_high_matches` | 7.14548475 / 6.239529375 | 17.0 / 17.0 | 16.0 / 14.0 | 17.0 / 17.0 |
| `flow_select_register_u64` | 5.37750375 / 7.398183625 | 13.0 / 19.0 | 13.0 / 15.0 | 13.0 / 19.0 |
| `fast_divisor_u64_div` | 7.067245875 / 7.76547775 | 20.0 / 21.0 | 20.0 / 18.0 | 20.0 / 21.0 |
| `fast_divisor_u32_rem` | 5.451802625 / 6.7518475 | 24.99951171875 / 16.0 | 25.0 / 14.0 | 25.0 / 16.0 |
| `uarch_arch_scalar_gather` | 66.91212625 / 68.231836125 | 182.0 / 121.0 | 150.0 / 94.0 | 182.0 / 121.0 |

### Runtime coverage limits

The ledger labels both PMU and gem5 cells for these probes `unsupported_in_pinned_reference`. The reason identifies which guest or simulator limits the comparison. Static results remain available above.

| Probe | Reason |
| --- | --- |
| `flow_select_register_cmp_u64` | Absent from the pinned Rust Probe enum |
| `fast_divisor_u64_div_branchless` | Absent from the pinned Rust Probe enum |
| `fast_divisor_u64_rem` | Present in Rust but absent from the C++ executable baseline |
| `fast_divisor_u64_pow2_rem` | Absent from the pinned Rust Probe enum |
| `x86_v3_gather` | Absent from the pinned Rust Probe enum and outside the simulator BMI/VEX instruction subset |
| `x86_v3_slow_pdep_gather` | Absent from the pinned Rust Probe enum and outside the simulator BMI/VEX instruction subset |
