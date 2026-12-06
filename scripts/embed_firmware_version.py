Import("env")
from pathlib import Path
import runpy
import re
root = Path(env.subst("$PROJECT_DIR"))
generated = Path(env.subst("$BUILD_DIR")) / "firmware_generated"
generated.mkdir(parents=True, exist_ok=True)
fingerprint = runpy.run_path(str(root / "scripts" / "firmware_build_id.py"))["fingerprint"](root)
header = generated / "firmware_build_generated.h"
content = '#pragma once\n#define TWATCH_BUILD_ID "' + fingerprint + '"\n'
if not header.exists() or header.read_text() != content:
    header.write_text(content)
env.Append(CPPPATH=[str(generated)])
version = re.search(r'^#define TWATCH_FW_VERSION "([^"]+)"', (root / "src" / "firmware_version.h").read_text(), re.M).group(1)
edition = "sdk" if "addon_sdk" in env.subst("$PIOENV") else "standard"
(generated.parent / "firmware-version.txt").write_text(
    f"Firmware: {version}\nEdition: {edition}\nSource build: {fingerprint}\n")
