#!/bin/bash
set -eo pipefail
# Arduino 2.0.17 tools/sdk/versions.txt. Keep the Arduino component used
# to generate the SDK separate from the core PlatformIO compiles.
checkout() {
    git init -q "$1"
    git -C "$1" fetch -q --depth=1 "https://github.com/$2.git" "$3"
    git -C "$1" checkout -q --detach FETCH_HEAD
}
git -C "$IDF_PATH" rev-parse HEAD | grep '^38eeba213a'
checkout . espressif/esp32-arduino-lib-builder 3eb9cb06afb534d37f47e98bca9f45e99126f81a
checkout components/arduino espressif/arduino-esp32 d75795f5e27eac7afea33b27a22d826cb4556c99
checkout components/esp-dl espressif/esp-dl 0632d2447dd49067faabe9761d88fa292589d5d9
checkout components/esp-rainmaker espressif/esp-rainmaker d8e93454f495bd8a414829ec5e86842b373ff555
checkout components/esp32-camera espressif/esp32-camera f0bb42917cddcfba2c32c2e2fb2875b4fea11b7a
checkout components/esp_littlefs joltwallet/esp_littlefs 41873c20fb5cdbcf28d7d6cc04e4bcb4a1305317
checkout components/espressif__esp-dsp espressif/esp-dsp 9b4a8b42b98f2f7cd614e47bb4d159acbe500bee
checkout components/arduino_tinyusb/tinyusb hathach/tinyusb a0e5626bc50d484a23f33000c48082179f0cc2dd
git -C components/esp_littlefs submodule update --init --recursive
git -C components/esp-rainmaker submodule update --init --recursive
patch -d "$IDF_PATH" -p1 < patches/i2s.diff
