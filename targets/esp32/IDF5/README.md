ESP32 IDF5 builds
=================

## Prepare your Espruino build environment for a migration

### IDF

Only [Step 1. Install Prerequisites](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32/get-started/linux-macos-setup.html) is required.

### Repo Espruino

```
git clone https://github.com/espruino/Espruino.git
```

now you have a folder named Espruino

### Provisoning IDF 5.5.3 for ESP32 devices

```
cd Espruino
source scripts/provision.sh ESP32
```

### Install QEMU emulator

Execute the [prerequisites](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32/api-guides/tools/qemu.html#prerequisites) for your build systen.

add qemu for xtensa and riscv32
```
python $IDF_PATH/tools/idf_tools.py install qemu-xtensa qemu-riscv32
cd esp-idf-5
source esp-idf/export.sh
cd ..
```

## Build Espruino for ESP32 with IDF5

### Source IDF environment - if you start a new shell

```
cd Espruino
source scripts/provision.sh ESP32
```

### Call make

```
cd Espruino
make clean
BOARD=ESP32 RELEASE=1 make
```

this create bin/build and copies required files from targets/esp32/IDF5 and saves firmaware in release specific folder like `espruino_2v28.2_esp32`

For a QEMU build use `BOARD=ESP32 QEMU_BUILD=1 RELEASE=1 make`.

### Flash

```
export PORT=/dev/ttyUSB0
BOARD=ESP32 RELEASE=1 make flash
BOARD=ESP32 RELEASE=1 make monitor      # exit with Ctrl-]
BOARD=ESP32 RELEASE=1 make flash-erase  # erases the whole flash, including saved code
```

To flash without building, see `targets/esp32/README_flash*.txt`.
