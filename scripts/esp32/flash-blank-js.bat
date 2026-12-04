REM esptool.py  --chip esp32 --port COM3 --baud 921600 --after soft_reset write_flash -z --flash_mode dio --flash_freq 80m --flash_size detect 0x320000 blank.bin
esptool.py  --chip esp32 --port COM3 --baud 921600 erase_region 0x320000 0xE0000
if %ERRORLEVEL% NEQ 0 (
   pause
)
