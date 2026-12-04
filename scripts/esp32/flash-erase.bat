esptool.py  --chip esp32  --baud 921600 --after hard_reset --port COM3 erase_flash
if %ERRORLEVEL% NEQ 0 (
   pause
)
