"""Offline regression checks for the compiled qualification gates."""
import subprocess
from unittest.mock import patch

import pytest

import ledger
import run_abi_codegen_matrix as abi
import run_compile_contract as contract
from test_foundation import passing_rows


@pytest.mark.parametrize("prefix", ["", '!"expected", '])
def test_branch_direction(prefix):
    ir = ('define i64 @flow_likely(i1 %0) {\n br i1 %0, label %1, label %2, !prof !42\n}\n'
          '!42 = !{!"branch_weights", ' + prefix + 'i32 2000, i32 1}\n')
    assert abi.direction(ir, "flow_likely")
    assert not abi.direction(ir.replace("2000", "0"), "flow_likely")
    assert not abi.direction(ir.replace("2000", "1"), "flow_likely")
    with pytest.raises(ValueError):
        abi.direction(ir.replace("!42 =", "!4 ="), "flow_likely")
    with pytest.raises(ValueError):
        abi.direction(ir, "flow_unlikely")


def test_symbol_extent():
    text = "0000 <pick>:\n   0: cmpq %rdi,%rsi\n   3: retq\n\n0010 <other>:\n  10: divq %rcx\n"
    assert abi.instructions(text, "pick") == ["cmpq %rdi,%rsi", "retq"]
    with pytest.raises(ValueError):
        abi.instructions(text, "missing")


def test_compiler_budgets():
    budgets = ledger.check_specs()[abi.SUITE]["parameters"]["codegen_budgets"]
    symbol = "flow_select_register_cmp_u64"
    clang, gcc = (budgets[cc][symbol] for cc in (abi.CLANG, abi.GCC))
    lines = ["cmpq", "movq", "cmovne", "retq"]
    assert not abi.opcode_errors(lines, clang)
    assert "max_instructions" in abi.opcode_errors(lines + ["nop"], clang)
    assert "setb" in abi.opcode_errors(["setb"], clang)
    assert "missing cmov" in abi.opcode_errors(["retq"], gcc)
    assert "jcc" in abi.opcode_errors(["jae", "cmovne"], gcc)
    assert not abi.opcode_errors(["testb", *lines], gcc)


@pytest.mark.parametrize("value", ["0.9", "0.0", "nan", "-1"])
def test_mca_failure(value, tmp_path):
    with patch.object(abi, "tool", return_value="llvm-mca"), patch.object(
            abi, "run", return_value=f"Block RThroughput: {value}"), pytest.raises(ValueError):
        abi.measure(tmp_path, "pick", ["retq"], ["znver4"], {"znver4": 0.8})


@pytest.mark.parametrize("code,output", [(1, "error: header missing"), (0, ""), (-9, "error: pointer storage")])
def test_diagnostic_required(tmp_path, code, output):
    with patch.object(subprocess, "run", return_value=subprocess.CompletedProcess([], code, output)), \
            pytest.raises(ValueError):
        contract.run(tmp_path, ["compiler"], reject="pointer storage")


@pytest.mark.parametrize("baseline,mutant", [("divq", "divq"), ("retq", "retq"), ("retq", "callq")])
def test_control_requires_real_div(tmp_path, baseline, mutant):
    params = ledger.check_specs()[abi.SUITE]["parameters"]
    ctx = ledger.RunContext("quick", tmp_path, True, params)
    with patch.object(abi, "compiler", return_value=["cc"]), patch.object(abi, "run"), \
            patch.object(abi, "disassemble", side_effect=[[baseline], [mutant]]), pytest.raises(ValueError):
        abi.negative_div(ctx)


@pytest.mark.parametrize("suite", [abi.SUITE, contract.SUITE])
def test_real_gate_required(suite):
    rows = passing_rows(suite)
    spec = ledger.check_specs()[suite]
    assert not ledger.reconcile(rows, suite, "quick", spec)
    rows[-1]["metrics"]["baseline_accepted"] = 0
    assert ledger.reconcile(rows, suite, "quick", spec)
    rows[-1]["metrics"].update(baseline_accepted=1, mutants_rejected=0)
    assert ledger.reconcile(rows, suite, "quick", spec)


@pytest.mark.parametrize("names", [[], ["bad|pattern"], ["ok", "ok"]])
def test_fixture_selection(names):
    import json
    with pytest.raises(ValueError):
        contract.fixture_names(json.dumps({"tests": [{"name": n} for n in names]}))


def test_weight_mutant_must_change(tmp_path):
    ctx = ledger.RunContext("quick", tmp_path, True, ledger.check_specs()[abi.SUITE]["parameters"])
    with patch.object(abi, "compiler", return_value=["cc"]), patch.object(abi, "run"), \
            patch.object(abi, "direction", return_value=True), pytest.raises(ValueError):
        abi.negative_weight(ctx)


def test_matrix_cannot_skip_cpu(tmp_path):
    ctx = ledger.RunContext("quick", tmp_path, True, ledger.check_specs()[abi.SUITE]["parameters"])

    def failed(directory, cc, cpu):
        directory.mkdir(parents=True)
        raise RuntimeError("compiler failure")

    with patch.object(abi, "build_checker"), patch.object(abi, "compile_probes", side_effect=failed) as probe, \
            pytest.raises(ValueError, match="audit failed"):
        abi.matrix(ctx, abi.CLANG)
    assert probe.call_count == 5


def test_mca_loop_back_edge():
    text = "0000 <hash>:\n  20: shrq $8, %rdi\n  24: jne 0x20 <hash+0x20>\n  28: retq\n"
    assert abi.instructions(text, "hash", labels=True) == [
        ".Lpc_20: shrq $8, %rdi", ".Lpc_24: jne .Lpc_20", ".Lpc_28: retq"]
