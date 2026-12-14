"""Select a private PM SDK for this SCons process only."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def validate(sdk):
    header = (sdk / "qio_qspi/include/sdkconfig.h").read_text()
    for macro in ("IDF_TARGET_ESP32S3", "PM_ENABLE", "FREERTOS_USE_TICKLESS_IDLE"):
        if "#define CONFIG_" + macro + " 1" not in header.splitlines():
            raise RuntimeError(f"{sdk} lacks CONFIG_{macro}")
    if "#define CONFIG_FREERTOS_HZ 1000" not in header.splitlines():
        raise RuntimeError("PM SDK requires the Arduino 1000 Hz tick")
    for name in ("lib/libesp_pm.a", "qio_qspi/libfreertos.a", "qio_qspi/libesp_system.a",
                 "ld/memory.ld", "include/esp_pm/include/esp_pm.h"):
        if not (sdk / name).is_file():
            raise RuntimeError(f"Incomplete PM SDK, missing {name}")


def prepare(stock, cache, recipe, override):
    version = json.loads((stock / "package.json").read_text())["version"]
    if version.split("+")[0] != "3.20017.241212":
        raise RuntimeError(f"Check PM SDK compatibility with Arduino package {version}")
    digest = hashlib.sha256(version.encode())
    for name in ("Dockerfile", "sources.sh", "defconfig.pm"):
        digest.update((recipe / name).read_bytes())
    if override:
        validate(override)
        digest.update(str(override.resolve()).encode())
        for file in sorted(override.rglob("*")):
            digest.update(str(file.stat().st_mtime_ns).encode())
    destination = cache / digest.hexdigest()[:12]
    target = Path("tools/sdk/esp32s3")
    if not destination.exists():
        cache.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=cache) as temp:
            private = Path(temp) / "core"
            shutil.copytree(stock, private, ignore=lambda path, names:
                            ["sdk"] if Path(path) == stock / "tools" else [])
            sdk = private / target
            if override:
                shutil.copytree(override, sdk)
            else:
                if not shutil.which("docker"):
                    raise RuntimeError("Install Docker with BuildKit or set CALLISTO_PM_SDK. See docs/power-save.md")
                sdk.mkdir(parents=True)
                subprocess.run(["docker", "build", "--output", "type=local,dest=" + str(sdk),
                                str(recipe)], check=True)
            validate(sdk)
            # idf_libs emits the app SDK only. Bootloaders are unchanged.
            shutil.copytree(stock / target / "bin", sdk / "bin", dirs_exist_ok=True)
            private.rename(destination)
    validate(destination / target)
    return destination


def install(env):
    project = Path(env.subst("$PROJECT_DIR"))
    platform = env.PioPlatform()
    resolve = platform.get_package_dir
    package = "framework-arduinoespressif32"
    override = os.environ.get("CALLISTO_PM_SDK")
    private = prepare(Path(resolve(package)), project / ".pio/pm",
                      project / "scripts/pm_sdk", Path(override) if override else None)

    # PlatformIO 6 caches the platform singleton for one environment process.
    # Both Arduino build scripts resolve the framework through this instance.
    def get_package_dir(name, *args, **kwargs):
        return str(private) if name == package else resolve(name, *args, **kwargs)
    platform.get_package_dir = get_package_dir


try:
    Import("env")
except NameError:
    pass
else:
    install(env)
