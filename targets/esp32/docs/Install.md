# Installation of Espruino
A build of Espruino consists of three binary files called:

* espruino-esp32.bin
* bootloader.bin
* partition-table.bin

These files are loaded into an ESP32 using the `esptool.py` command.  An example
of usage would be:

```
esptool.py \
  --chip esp32 \
  --port "/dev/ttyUSB0" \
  --baud 921600 \
  write_flash \
  -z \
  --flash_mode "dio" \
  --flash_freq "80m" \
  --flash_size detect \
  0x1000 bootloader.bin \
  0x8000 partition-table.bin \
  0x10000 espruino-esp32.bin
```

For ESP32-C3 and ESP32-S3 see `targets/esp32/README_flash_C3.txt` and
`targets/esp32/README_flash_S3.txt` (bootloader at `0x0`).

Remember to put your ESP32 into flash mode before running the command and then
reboot after loading the program.

The JavaScript development tooling (WebIDE) is best run through Chrome by installing
the [Espruino Web IDE](https://chrome.google.com/webstore/detail/espruino-web-ide/bleoifhkdalbjfbobjackfdifdneehpo).
