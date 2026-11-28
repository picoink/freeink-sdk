#!/usr/bin/env python3
"""Build the Read Pico S3 Arduino libraries using the pinned firmware toolchain."""
import argparse
import hashlib
import json
import shutil
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "bluetooth-pan"))
from build import IDF_COMMIT, PLATFORM, prepare_framework, prepare_tinyusb, run


def export(core, output):
    source = core / "packages/framework-arduinoespressif32-libs"
    config = (source / "esp32s3/qio_opi/include/sdkconfig.h").read_text().splitlines()
    for symbol in ("ESP32S3_DATA_CACHE_64KB", "ESP32S3_DATA_CACHE_LINE_64B",
                   "SPIRAM_SPEED_120M", "ESPTOOLPY_FLASHFREQ_120M", "SPI_FLASH_HPM_ON",
                   "BT_NIMBLE_ROLE_CENTRAL", "BT_NIMBLE_GATT_CLIENT", "TINYUSB_MSC_ENABLED"):
        if f"#define CONFIG_{symbol} 1" not in config:
            raise RuntimeError(f"Unexpected framework configuration: missing CONFIG_{symbol}")
    if "#define CONFIG_TINYUSB_HOST_ENABLED 1" in config:
        raise RuntimeError("Expected a device-only USB profile")
    marker = "freeink-read-pico.json"
    if output.exists() and not (output / marker).is_file():
        raise RuntimeError(f"Select an unused output directory: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        package = Path(staging) / "package"
        package.mkdir()
        for path in source.iterdir():
            if path.name.startswith("esp32") and path.name != "esp32s3":
                continue
            if path.name in ("sdkconfig", ".piopm"):
                continue
            if path.is_dir():
                shutil.copytree(path, package / path.name)
            else:
                shutil.copy2(path, package / path.name)
        # Arduino-only links do not include the hybrid sketch's log wrapper.
        chip = package / "esp32s3"
        script = chip / "pioarduino-build.py"
        script.write_text(script.read_text().replace('        "-Wl,--wrap=log_printf",\n', ''))
        flags = chip / "flags/ld_flags"
        flags.write_text(flags.read_text().replace(" -Wl,--wrap=log_printf ", " "))
        metadata = json.loads((package / "package.json").read_text())
        metadata["version"] = "6.1.0+freeink.readpico.1"
        (package / "package.json").write_text(json.dumps(metadata, indent=2) + "\n")
        (package / marker).write_text(json.dumps({"idf": IDF_COMMIT, "sdkconfig_sha256":
            hashlib.sha256((HERE / "read-pico.sdkconfig").read_bytes()).hexdigest()}, indent=2) + "\n")
        previous = Path(staging) / "previous"
        if output.exists():
            output.rename(previous)
        try:
            package.rename(output)
        except OSError:
            if previous.exists():
                previous.rename(output)
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core-dir", type=Path, default=Path(".tools/read-pico-platformio"))
    parser.add_argument("--work-dir", type=Path, default=Path(".tools/read-pico-build"))
    parser.add_argument("--output", type=Path, default=Path(".tools/read-pico-libs"))
    parser.add_argument("--export-only", action="store_true")
    args = parser.parse_args()
    core, work, output = (p.resolve() for p in (args.core_dir, args.work_dir, args.output))
    if core == output or work == output or core in output.parents or work in output.parents:
        parser.error("Output must be separate from the package and build directories")
    if not args.export_only:
        cache, _, env, pio = prepare_framework(core, work, "esp32s3")
        prepare_tinyusb(work, cache)
        shutil.copy2(HERE / "read-pico.sdkconfig", work / "read-pico.sdkconfig")
        (work / "platformio.ini").write_text(f"""[env:read_pico]
platform = {PLATFORM}
board = esp32-s3-devkitc1-n16r8
framework = arduino
board_build.flash_mode = qio
board_build.arduino.memory_type = qio_opi
custom_sdkconfig = file://read-pico.sdkconfig
""")
        (work / "src").mkdir(exist_ok=True)
        (work / "src/main.cpp").write_text("#include <Arduino.h>\nvoid setup() {}\nvoid loop() {}\n")
        (work / "CMakeLists.txt").write_text('cmake_minimum_required(VERSION 3.22)\n'
            'include($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(read_pico)\n')
        run([*pio, "run", "--project-dir", work], env=env)
    export(core, output)


if __name__ == "__main__":
    main()
