How to flash Espruino ESP32C3
=============================

For browser-based flashing of the official release builds, use the Espruino flasher:

  https://www.espruino.com/Espressif%20Flash

To flash the files in this package via a serial port, use esptool.py:

esptool.py -p (PORT) -b 460800 --before default_reset --after hard_reset  \
    --chip esp32c3  write_flash \
    --flash_mode dio --flash_size detect --flash_freq 80m  \
    0x0 bootloader.bin  \
    0x8000 partition-table.bin  \
    0x10000 espruino-esp32c3.bin
