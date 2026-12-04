esptool.py  --chip esp32 --port COM3 --baud 921600 --after hard_reset write_flash -z --flash_mode dio --flash_freq 80m --flash_size detect 0x1000 ../../bin/build/bootloader/bootloader.bin 0x10000 ../../bin/build/espruino.bin 0x8000 ../../bin/build/partition_table/partition-table.bin
if %ERRORLEVEL% NEQ 0 (
   pause
)
