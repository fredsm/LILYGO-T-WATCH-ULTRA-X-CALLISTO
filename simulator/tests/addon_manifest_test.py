"""Host contract vectors; no firmware or add-on execution."""
import copy
import json
import sys
import unittest
from pathlib import Path

from jsonschema.exceptions import ValidationError

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
from check_addon_manifest import MAX_BYTES, validate_manifest

FIXTURE = Path(__file__).parent / "fixtures/addons/mixed-manifest.json"


class ManifestContract(unittest.TestCase):
    def setUp(self):
        self.manifest = json.loads(FIXTURE.read_text(encoding="utf-8"))

    def check(self):
        return validate_manifest(json.dumps(self.manifest).encode("utf-8"))

    def invalid(self):
        with self.assertRaises((ValueError, ValidationError)):
            self.check()

    def test_mixed_runtimes(self):
        self.assertEqual([tool["runtime"] for tool in self.check()["tools"]],
                         ["json", "lua", "elf"])

    def test_native_ui_optional(self):
        self.manifest["tools"][2]["ui"] = "ui/native.json"
        self.check()

    def test_duplicate_tool(self):
        self.manifest["tools"].append(copy.deepcopy(self.manifest["tools"][0]))
        self.invalid()

    def test_duplicate_json_key(self):
        with self.assertRaises(ValueError):
            validate_manifest(b'{"id":"a.b","id":"c.d"}')

    def test_missing_lua_entry(self):
        del self.manifest["tools"][1]["entry"]
        self.invalid()

    def test_json_cannot_execute_code(self):
        self.manifest["tools"][0]["entry"] = "bin/tool.elf"
        self.invalid()

    def test_lua_source_only(self):
        self.manifest["tools"][1]["entry"] = "scripts/tool.luac"
        self.invalid()

    def test_native_requires_abi(self):
        del self.manifest["tools"][2]["abi"]
        self.invalid()

    def test_native_requires_target(self):
        self.manifest["tools"][2]["target"] = "esp32c3"
        self.invalid()

    def test_unsupported_runtime(self):
        self.manifest["tools"][0]["runtime"] = "micropython"
        self.invalid()

    def test_diagnostics_permission(self):
        self.manifest["tools"][0]["permissions"] = ["diagnostics.read"]
        self.check()

    def test_https_origins(self):
        self.manifest["sdk"] = {"major": 1, "minor": 4}
        tool = self.manifest["tools"][0]
        tool["permissions"] = ["network.https"]
        tool["https_origins"] = ["https://watch.webtoweb.net", "https://other.test:444"]
        self.check()
        tool["https_origins"] = ["https://watch.webtoweb.net:443"]
        self.invalid()
        tool["https_origins"] = ["https://watch.webtoweb.net"]
        tool["permissions"] = []
        self.invalid()

    def test_permission_unknown(self):
        self.manifest["tools"][0]["permissions"] = ["hardware.raw"]
        self.invalid()

    def test_no_self_granted_trust(self):
        self.manifest["trusted"] = True
        self.invalid()

    def test_heap_cap(self):
        self.manifest["tools"][1]["resources"]["heap_kib"] = 513
        self.invalid()

    def test_image_only_native(self):
        self.manifest["tools"][1]["resources"]["image_kib"] = 64
        self.invalid()

    def test_native_image_cap(self):
        self.manifest["tools"][2]["resources"]["image_kib"] = 257
        self.invalid()

    def test_path_rejections(self):
        for path in ("../x.json", "/x.json", "a/../b.json", "a//b.json",
                     "a\\b.json", "c:x.json", "a./x.json", "UP.json",
                     "con.json", "a/nul.json", "a/x.json\n"):
            with self.subTest(path=path):
                self.manifest["tools"][0]["ui"] = path
                self.invalid()

    def test_id_newline(self):
        self.manifest["tools"][0]["id"] = "status\n"
        self.invalid()

    def test_reserved_id(self):
        self.manifest["id"] = "con.example"
        self.invalid()
        self.manifest["id"] = "net.example"
        self.manifest["tools"][0]["id"] = "nul"
        self.invalid()

    def test_display_name_controls(self):
        for name in ("Name\n", "Name\u0085", "Name\ud800"):
            with self.subTest(name=repr(name)):
                self.manifest["tools"][0]["name"] = name
                self.invalid()

    def test_version_range(self):
        self.manifest["version"] = "65536.0.0"
        self.invalid()

    def test_oversized_manifest(self):
        with self.assertRaises(ValueError):
            validate_manifest(b" " * (MAX_BYTES + 1))

    def test_bad_utf8_and_non_json(self):
        for raw in (b"\xff", b"NaN", b"Infinity", b""):
            with self.subTest(raw=raw), self.assertRaises(ValueError):
                validate_manifest(raw)

    def test_tools_bounds(self):
        for count in (0, 17):
            with self.subTest(count=count):
                self.manifest["tools"] = [
                    {"id": f"tool-{i}", "name": "Tool", "runtime": "json", "ui": "ui/tool.json"}
                    for i in range(count)
                ]
                self.invalid()


if __name__ == "__main__":
    unittest.main()
