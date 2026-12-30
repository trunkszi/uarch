"""Distinguish incomplete reflection runs from ordinary translation units."""

from cli import cmd_tidy

MISSING = "x.hpp:2:1: fatal error: 'meta' file not found"


def test_plain_source_is_strict(tmp_path):
    source = tmp_path / "plain.cc"
    source.write_text("// #include <meta>\nint value;\n")
    for code, text in [(1, MISSING), (0, "plain.cc:1:1: warning: wrong type")]:
        failure, skipped = cmd_tidy._audit_source(source, code, text, capable=False)
        assert failure and not skipped
    assert cmd_tidy._audit_source(source, 0, "", capable=False) == ("", False)


def test_reflection_chain(tmp_path):
    source = tmp_path / "unit.cc"
    source.write_text('#include "x.hpp"\n')
    (tmp_path / "x.hpp").write_text('#include "unit.cc"\n#include <meta>\n')
    assert cmd_tidy._audit_source(source, 1, MISSING, capable=False) == ("", True)
    assert cmd_tidy._audit_source(source, 1, MISSING, capable=True)[0]
    mixed = MISSING + "\nplain.hpp:2:1: warning: unrelated [bugprone-sizeof-expression]"
    assert cmd_tidy._audit_source(source, 1, mixed, capable=False)[0]


def test_compile_include_directory(tmp_path):
    source = tmp_path / "unit.cc"
    source.write_text('#include "verify.hpp"\n')
    headers = tmp_path / "target headers"
    headers.mkdir()
    (headers / "verify.hpp").write_text("#include <meta>\n")
    for flags in (["-Itarget headers"], ["-I", "target headers"]):
        entry = {"directory": str(tmp_path), "arguments": ["clang++", *flags]}
        assert cmd_tidy._audit_source(
            source, 1, MISSING, capable=False, commands=[entry]
        ) == ("", True)


def test_expansion_without_meta(tmp_path):
    source = tmp_path / "unit.cc"
    source.write_text('#include "lanes.hpp"\n')
    header = tmp_path / "lanes.hpp"
    header.write_text("// template for (auto lane : lanes) {}\n")
    assert not cmd_tidy._includes_meta(source)
    header.write_text("template for (constexpr auto lane : lanes) {}\n")
    assert cmd_tidy._includes_meta(source)
