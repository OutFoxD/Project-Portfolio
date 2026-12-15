#!/bin/sh
# Alle Tests auf dem PC – laufen auf GitHub vor jedem Bauen; scheitert einer, wird nichts veröffentlicht.
#  1. Einheiten: Diagnose-Auswertung, Einstellungen, Klatsch-Kalibrierung
#  2. Start-Simulator: die ganze Firmware mit fehlenden / versagenden Bauteilen (hostsim/run.py)
#  3. Empfänger (empfaenger.py): hello/Token, WAV + JSON, Lücken
set -e
cd "$(dirname "$0")"
FW=../MicArray
OUT=hostsim/build
mkdir -p $OUT
CXX="g++ -std=gnu++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -w -pthread -Ihostsim/mock -I$FW -DSIM_NO_MAIN"
export ASAN_OPTIONS=detect_leaks=0 SIM_NVS=$OUT/unit_nvs
echo "== Diagnose-Auswertung"
rm -f $OUT/unit_nvs
$CXX diag_test.cpp hostsim/sim.cpp $FW/api.cpp $FW/settings.cpp $FW/sensors.cpp $FW/health.cpp clips_stub.cpp -o $OUT/diag_test
(cd $OUT && ./diag_test | tail -1)
echo "== Einstellungen"
rm -f $OUT/unit_nvs
$CXX settings_test.cpp hostsim/sim.cpp $FW/api.cpp $FW/settings.cpp $FW/sensors.cpp $FW/health.cpp clips_stub.cpp -o $OUT/settings_test
(cd $OUT && ./settings_test | tail -1)
echo "== Klatsch-Kalibrierung"
$CXX calib_test.cpp hostsim/sim.cpp -o $OUT/calib_test
(cd $OUT && python3 ../../gen_claps.py 0.10 7 300 >/dev/null && ./calib_test)
echo "== Klatsch-Kalibrierung mit Nachhall (Zimmer, laut)"
(cd $OUT && python3 ../../gen_claps.py 0.10 8 300 0.3 60000 >/dev/null && ./calib_test)
echo "== Start-Simulator"
hostsim/build.sh
python3 hostsim/run.py
echo "== Empfänger"
python3 receiver_test.py
