"""Opt-in PlatformIO hook: verify the pinned Lua archive and build only core/base/math."""
Import("env")  # provided by PlatformIO
import hashlib
from pathlib import Path
import tarfile
import tempfile
from urllib.request import urlopen

version = "5.4.9"
digest = "2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6"
core = "lapi lauxlib lbaselib lcode lctype ldebug ldo ldump lfunc lgc llex lmathlib lmem lobject lopcodes lparser lstate lstring ltable ltm lundump lvm lzio".split()
dest = Path(env.subst("$PROJECT_DIR")) / ".pio" / ("lua-" + version)
marker = dest / digest
if not marker.is_file() or not all((dest / (name + ".c")).is_file() for name in core):
    dest.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryFile() as archive:
        with urlopen("https://www.lua.org/ftp/lua-" + version + ".tar.gz", timeout=60) as response:
            data = response.read(2 * 1024 * 1024 + 1)
        if len(data) > 2 * 1024 * 1024 or hashlib.sha256(data).hexdigest() != digest:
            raise RuntimeError("Lua release checksum mismatch")
        archive.write(data)
        archive.seek(0)
        with tarfile.open(fileobj=archive, mode="r:gz") as tar:
            prefix = "lua-" + version + "/src/"
            for member in tar:
                if member.isfile() and member.name.startswith(prefix):
                    name = member.name[len(prefix):]
                    if "/" not in name and (name.endswith(".h") or name in [x + ".c" for x in core]):
                        (dest / name).write_bytes(tar.extractfile(member).read())
    marker.touch()
env.Append(CPPPATH=[str(dest)])
env.Append(CPPDEFINES=[("LUAI_MAXCCALLS", 40)])
env.BuildSources("$BUILD_DIR/twatch_lua", str(dest), src_filter=["-<*>"] + ["+<" + name + ".c>" for name in core])
