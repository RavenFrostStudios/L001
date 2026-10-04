#!/usr/bin/env python3
# L001 - Created by RavenFrostStudios.
# Copyright (c) 2026 RavenFrostStudios.
"""Validate the repository's JSON Schema subset without third-party packages."""

import json
import re
import sys


with open(sys.argv[1], encoding="utf-8") as stream:
    root = json.load(stream)


def validate(value, schema, where="$"):
    if "$ref" in schema:
        pointer = schema["$ref"]
        assert pointer.startswith("#/$defs/")
        return validate(value, root["$defs"][pointer.rsplit("/", 1)[1]], where)
    if "oneOf" in schema:
        matches = 0
        for choice in schema["oneOf"]:
            try:
                validate(value, choice, where)
            except AssertionError:
                pass
            else:
                matches += 1
        assert matches == 1, f"{where}: expected exactly one schema alternative"
    kinds = schema.get("type")
    if kinds is not None:
        if isinstance(kinds, str):
            kinds = [kinds]
        typed = {
            "object": lambda x: isinstance(x, dict),
            "array": lambda x: isinstance(x, list),
            "string": lambda x: isinstance(x, str),
            "integer": lambda x: isinstance(x, int) and not isinstance(x, bool),
            "boolean": lambda x: isinstance(x, bool),
            "null": lambda x: x is None,
        }
        assert any(typed[kind](value) for kind in kinds), f"{where}: wrong type"
    if "const" in schema:
        assert value == schema["const"], f"{where}: wrong constant"
    if "enum" in schema:
        assert value in schema["enum"], f"{where}: wrong enum value"
    if isinstance(value, dict):
        for key in schema.get("required", []):
            assert key in value, f"{where}: missing {key}"
        properties = schema.get("properties", {})
        if schema.get("additionalProperties") is False:
            assert set(value) <= set(properties), f"{where}: unexpected properties"
        for key, item in value.items():
            if key in properties:
                validate(item, properties[key], f"{where}.{key}")
    if isinstance(value, list):
        assert len(value) <= schema.get("maxItems", len(value)), f"{where}: too many items"
        for index, item in enumerate(value):
            validate(item, schema.get("items", {}), f"{where}[{index}]")
    if isinstance(value, str):
        assert len(value) >= schema.get("minLength", 0), f"{where}: too short"
        assert len(value) <= schema.get("maxLength", len(value)), f"{where}: too long"
        if "pattern" in schema:
            assert re.search(schema["pattern"], value), f"{where}: pattern mismatch"
    if isinstance(value, int) and not isinstance(value, bool):
        assert value >= schema.get("minimum", value), f"{where}: below minimum"
        assert value <= schema.get("maximum", value), f"{where}: above maximum"


assert root["$schema"] == "https://json-schema.org/draft/2020-12/schema"
for path in sys.argv[2:]:
    with open(path, encoding="utf-8") as stream:
        document = json.load(stream)
    validate(document, root)
    for diagnostic in document.get("diagnostics", []):
        span = diagnostic["span"]
        if span is not None:
            assert span["start"] <= span["end"], f"{path}: non-half-open span"
            assert (span["line"], span["column"]) <= (
                span["end_line"], span["end_column"]
            ), f"{path}: reverse text position"
