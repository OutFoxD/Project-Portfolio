#!/bin/sh
# Baut den Start-Simulator: die ganze Firmware gegen die Nachbauten in mock/, mit Address- und UB-Sanitizer
set -e
cd "$(dirname "$0")"
FW=../../MicArray
mkdir -p build
printf '#include "%s/MicArray.ino"\n' "$(cd $FW && pwd)" > build/ino.cpp
g++ -std=gnu++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer \
    -Wall -Wno-unused-function -Wno-unused-variable -Wno-format-truncation -Wno-missing-field-initializers \
    -Imock -I$FW -DSIM=1 -pthread \
    sim.cpp sim_fs.cpp build/ino.cpp $FW/api.cpp $FW/clips.cpp $FW/audio.cpp $FW/calib.cpp $FW/health.cpp $FW/imu_bmi160.cpp $FW/leds.cpp \
    $FW/link_ble.cpp $FW/link_usb.cpp $FW/link_ws.cpp $FW/power.cpp $FW/settings.cpp $FW/sensors.cpp $FW/storage.cpp $FW/web.cpp \
    -o build/sim
echo "build/sim ok"
