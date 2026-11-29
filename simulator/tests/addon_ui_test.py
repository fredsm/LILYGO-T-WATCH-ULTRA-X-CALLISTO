import copy
import importlib.util
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
from check_addon_ui import validate_ui

class UiTests(unittest.TestCase):
    def setUp(self):
        self.doc = json.loads((ROOT / "addons/examples/hello-json/ui/main.json").read_text())
    def check(self, doc):
        return validate_ui(json.dumps(doc).encode())
    def test_examples(self):
        for name in ("hello-json","hello-lua"):
            validate_ui((ROOT / "addons/examples" / name / "ui/main.json").read_bytes())
    def test_bad_actions(self):
        self.doc["screens"][0]["widgets"][1]["on_click"]["target"]="missing"
        with self.assertRaises(ValueError):
            self.check(self.doc)
    def test_unknown_field(self):
        self.doc["screens"][0]["widgets"][0]["x"]=10
        with self.assertRaises(Exception):
            self.check(self.doc)
    def test_invalid_password_copy(self):
        w=self.doc["screens"][0]["widgets"][2]
        w["type"]="password"
        with self.assertRaises(ValueError):
            self.check(self.doc)
    def test_invalid_range(self):
        self.doc["screens"][0]["widgets"][3]["max"]=-11
        with self.assertRaises(ValueError):
            self.check(self.doc)
    def test_duplicate_id(self):
        self.doc["screens"][0]["widgets"].append(copy.deepcopy(self.doc["screens"][0]["widgets"][0]))
        with self.assertRaises(ValueError):
            self.check(self.doc)
    def test_duplicate_key_and_float(self):
        with self.assertRaises(ValueError):
            validate_ui(b'{"ui_version":1,"ui_version":1}')
        with self.assertRaises(ValueError):
            validate_ui(b'{"ui_version":1.0}')
    def test_text_byte_limit(self):
        self.doc["screens"][0]["widgets"][0]["text"]="é"*81
        with self.assertRaises(ValueError):
            self.check(self.doc)

if __name__ == "__main__":
    unittest.main()
