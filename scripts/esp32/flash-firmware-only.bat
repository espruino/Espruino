esptool.py  --chip esp32 --port COM3 --baud 921600  write_flash -z --flash_mode dio --flash_freq 80m --flash_size detect 0x10000 ../../bin/build/espruino.bin
if %ERRORLEVEL% NEQ 0 (
   pause
)
REM  --after hard_reset