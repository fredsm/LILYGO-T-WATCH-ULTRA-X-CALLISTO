#!/usr/bin/env python3
"""Preflight a v1 JSON UI document; the watch revalidates it at activation."""
import argparse
import json
import re
from pathlib import Path
from jsonschema import Draft202012Validator
from check_addon_manifest import _unique_object, _reject_constant

SCHEMA = Path(__file__).resolve().parents[1] / "config/addons/ui.v1.schema.json"
def text_bytes(value, multiline=False):
    if len(value.encode("utf-8")) > 160 or any(
        (ord(c) < 32 and not (multiline and c == "\n")) or 127 <= ord(c) <= 159 for c in value):
        raise ValueError("Invalid text or exceeded 160-byte text limit")
    return len(value.encode("utf-8"))

def validate_ui(raw):
    if not 0 < len(raw) <= 16384:
        raise ValueError("JSON UI must be 1–16384 bytes")
    doc = json.loads(raw.decode("utf-8"), object_pairs_hook=_unique_object, parse_constant=_reject_constant, parse_float=_reject_constant)
    Draft202012Validator(json.loads(SCHEMA.read_text())).validate(doc)
    nodes = {}
    for s in doc["screens"]:
        if not re.fullmatch(r"[a-z][a-z0-9_-]{0,31}",s["id"]):
            raise ValueError("Invalid screen ID")
        if s["id"] in nodes:
            raise ValueError("Duplicate widget/screen ID")
        text_bytes(s["title"])
        nodes[s["id"]] = ("screen", s["id"], 0, s)
        for w in s["widgets"]:
            k, name = w["type"], w["id"]
            if not re.fullmatch(r"[a-z][a-z0-9_-]{0,31}",name):
                raise ValueError("Invalid widget ID")
            if name in nodes:
                raise ValueError("Duplicate widget/screen ID")
            p = nodes.get(w.get("parent", s["id"]))
            if not p or p[1] != s["id"] or p[0] not in ("screen", "container") or p[2] >= 4:
                raise ValueError("Invalid parent or nesting")
            nodes[name] = (k, s["id"], p[2]+1, w)
            length = text_bytes(w.get("text", ""), k == "label")
            if k == "container" and "text" in w:
                raise ValueError("Container text not allowed")
            if k == "slider":
                if not {"min", "max", "value"} <= w.keys() or not w["min"] <= w["value"] <= w["max"] or not 0 < w["max"]-w["min"] <= 1000000:
                    raise ValueError("Invalid slider range")
            elif "min" in w or "max" in w:
                raise ValueError("Range only allowed on slider")
            if k == "toggle":
                if w.get("value", 0) not in (0, 1):
                    raise ValueError("Invalid toggle value")
            elif k != "slider" and "value" in w:
                raise ValueError("Value not accepted")
            editing = k in ("text", "number", "password")
            if editing:
                if length > w.get("input_limit",64) or (k == "password" and length):
                    raise ValueError("Invalid initial input")
                if k == "number" and any(c not in "0123456789" for c in w.get("text","").removeprefix("-")):
                    raise ValueError("Invalid numeric input")
            elif "input_limit" in w:
                raise ValueError("Input limit on non-input")
    if len(nodes) > 48 or nodes.get(doc["start"], (None,))[0] != "screen":
        raise ValueError("Widget budget or start screen invalid")
    for k, _, _, w in nodes.values():
        if k == "screen":
            continue
        for event, allowed in (("on_click", ("button",)),("on_change", ("toggle","slider","text","number")),("on_submit", ("text","number","password"))):
            if event not in w:
                continue
            if k not in allowed:
                raise ValueError("Invalid event for widget")
            a = w[event]
            op = a["action"]
            if op in ("back","exit"):
                continue
            target = nodes.get(a["target"])
            if not target:
                raise ValueError("Unknown action target")
            if op == "navigate":
                if target[0] != "screen":
                    raise ValueError("Navigation requires screen")
            elif op == "set_value":
                tw = target[3]
                if target[0] == "toggle":
                    if a["value"] not in (0,1):
                        raise ValueError("Invalid toggle value")
                elif target[0] != "slider" or not tw["min"] <= a["value"] <= tw["max"]:
                    raise ValueError("Invalid value target")
            else:
                if target[0] != "label":
                    raise ValueError("Action requires label")
                if op == "set_text":
                    text_bytes(a["text"],True)
                if op == "copy_text" and k not in ("text","number"):
                    raise ValueError("Only ordinary text/numeric input can be copied")
                if op == "show_value" and k not in ("slider","toggle"):
                    raise ValueError("Only slider/toggle values can be displayed")
    return doc

if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ui",type=Path)
    args=parser.parse_args()
    try:
        with args.ui.open("rb") as f:
            validate_ui(f.read(16385))
    except Exception as e:
        parser.exit(1,f"Invalid UI: {e}\n")
    print("Valid JSON UI v1")
