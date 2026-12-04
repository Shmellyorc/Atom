#!/usr/bin/env python3
"""Check editor metadata against the modules and exports registered by Atom."""

from collections import defaultdict
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "src"


def entries(relative):
    text = (SRC / relative).read_text()
    tables = re.findall(r"NativeEntry entries\[\]\s*=\s*\{(.*?)\};", text, re.S)
    assert tables, relative
    return {name for table in tables for name in re.findall(r'\{\s*"([A-Za-z_]+[0-9]*)"\s*,', table)}


def string_table(relative, table):
    text = (SRC / relative).read_text()
    body = re.search(rf"\b{table}\[\]\s*=\s*\{{(.*?)\}};", text, re.S)[1]
    return set(re.findall(r'"([A-Za-z_]+[0-9]*)"', body))


def verify_arities(files, arities):
    checked = 0
    definition = re.compile(r"^(?:(?:static )?AtomStatus (\w+)\([^;]*?\)|NATIVE\((\w+)\))"
                            r"\n\{\n(.*?)^\}", re.M | re.S)
    for module, paths in files.items():
        contents = [(SRC / path).read_text() for path in paths]
        bodies = {match[1] or match[2]: match[3] for text in contents for match in definition.finditer(text)}
        for text in contents:
            for table in re.findall(r"NativeEntry entries\[\]\s*=\s*\{(.*?)\};", text, re.S):
                for name, function in re.findall(r'\{\s*"(\w+)"\s*,\s*(\w+)', table):
                    body = bodies.get(function, "")
                    # These overloads have additional arity branches.
                    if function == "core_create" or (module == "binary" and name == "fixed"):
                        continue
                    guard = re.search(r"^    if \((argc|count) (!=|<|>) (\d+)"
                                      r"(?: \|\| \1 > (\d+))?", body, re.M)
                    if not guard:
                        continue
                    _, op, required, maximum = guard.groups()
                    required = int(required)
                    minimum, limit = arities[module, name]
                    if op == "!=":
                        assert (required, required) == (minimum, limit), (module, name, guard[0])
                    elif op == "<":
                        assert required == minimum, (module, name, guard[0])
                        if maximum:
                            assert int(maximum) == limit, (module, name, guard[0])
                    else:
                        assert required == limit, (module, name, guard[0])
                    checked += 1
    assert checked > 50, checked
    return checked


def verify():
    source = (SRC / "lsp/stdlib.def").read_text()
    actual = defaultdict(set)
    arities = {}
    pattern = r'API\("([^"]*)", "([^"]+)", (NULL|"[^"]*"), (NULL|"[^"]+"), "([^"]+)", (\w+)\)'
    for line in source.splitlines():
        if not line.startswith("API("):
            continue
        row = re.fullmatch(pattern, line)
        assert row, line
        module, name, parameters, result, docs, availability = row.groups()
        assert name not in actual[module], (module, name)
        assert docs.endswith(".") and availability in {"ALWAYS", "UV", "REGEX", "TLS"}
        actual[module].add(name)
        if parameters == "NULL":
            assert result != "NULL", line
        else:
            labels = parameters[1:-1].split(", ") if parameters != '""' else []
            assert len(labels) == len(set(labels))
            min_args = sum(not label.endswith('?') and not label.startswith('...') for label in labels)
            max_args = None if any(label.startswith('...') for label in labels) else len(labels)
            arities[module, name] = (min_args, max_args)
            for i, label in enumerate(labels):
                assert re.fullmatch(r"(?:\.\.\.)?[a-z][a-z0-9_]*\??", label), label
                if label.startswith("..."):
                    assert i == len(labels) - 1, line
                if label.endswith("?") and i + 1 < len(labels):
                    assert labels[i + 1].endswith("?") or labels[i + 1].startswith("..."), line
    files = {module: [f"stdlib/{module}.c"] for module in
             "math collection binary runtime text task archive sqlite json random time os path resource".split()}
    files.update({
        "net": ["net/module.c"], "http": ["http/common.c", "http/client.c", "http/server.c"],
        "crypto": ["crypto/crypto.c", "crypto/aead.c"], "ffi": ["ffi/library.c", "ffi/pointer.c", "ffi/callback.c"],
        "fs": ["stdlib/file.c", "stdlib/filesystem.c"], "": ["stdlib/core.c"],
    })
    files["binary"].append("stdlib/encoding.c")
    files["os"].append("stdlib/process.c")
    expected = defaultdict(set)
    for module, paths in files.items():
        for path in paths:
            if "NativeEntry entries[]" in (SRC / path).read_text():
                expected[module] |= entries(path)
    core = (SRC / "stdlib/core.c").read_text()
    expected[""] |= set(re.findall(r'atom_register\(vm, "([a-z]+)"', core))
    for table in ("unary_ops", "binary_ops", "constants"):
        expected["math"] |= string_table("stdlib/math.c", table)
    expected["runtime"] |= string_table("stdlib/runtime.c", "names")
    os_source = (SRC / "stdlib/os.c").read_text()
    expected["os"] |= set(re.findall(r'module_(?:value|text)\(vm, module, "(\w+)"', os_source))
    catalog = (SRC / "stdlib/catalog.h").read_text()
    assert set(expected) == {""} | set(re.findall(r"ATOM_MODULE\((\w+),", catalog))
    for module in set(expected) | set(actual):
        assert expected.get(module) == actual.get(module), (
            module, "missing", expected.get(module, set()) - actual[module],
            "outdated", actual[module] - expected.get(module, set()))
    assert (ROOT / "editors/vscode/LICENSE").read_bytes() == (ROOT / "LICENSE").read_bytes()
    checked = verify_arities(files, arities)
    print(f"Validated {sum(map(len, actual.values()))} metadata records across {len(expected) - 1} modules and core, "
          f"including {checked} runtime arity guards.")


if __name__ == "__main__":
    verify()
