"""Correct SensorLib 0.3.4 callback bounds on the Xtensa GCC 8 path."""
from pathlib import Path


def patch_callbacks(path):
    raw = path.read_bytes()
    newline = b"\r\n" if b"\r\n" in raw else b"\n"
    start = b"void call(uint8_t sensor_id, uint8_t *data, uint32_t size, uint64_t *timestamp)"
    old = newline.join([start, b"    {", b"#ifdef USE_CUSTOM_VECTOR",
                        b"        for (uint32_t i = 0; i < size; i++) {"])
    new = old.replace(b"i < size;", b"i < this->size;")
    if raw.count(start) != 1 or raw.count(old) + raw.count(new) != 1:
        raise RuntimeError(f"Unexpected SensorLib callback dispatcher in {path}")
    if old in raw:
        path.write_bytes(raw.replace(old, new))


try:
    Import("env")
except NameError:
    pass
else:
    deps = Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env.subst("$PIOENV")
    patch_callbacks(deps / "SensorLib/src/bosch/BoschParseCallbackManager.hpp")
