#!/bin/sh
# Records android/pgo/cabinet.profdata on the connected cabinet: an instrumented build plays an
# autoplay race (OutRun2SP, gas held) past its second stage change. Set ANDROID_SERIAL when more
# than one device is connected. The cabinet is left with the instrumented app: install a normal build after.
set -e
cd "$(dirname "$0")/.."
SDK=${ANDROID_HOME:-$HOME/Library/Android/sdk}; ADB=$SDK/platform-tools/adb
PROFDATA=$(ls "$SDK"/ndk/29*/toolchains/llvm/prebuilt/*/bin/llvm-profdata | tail -1)
H=/sdcard/Android/data/org.outrun.android/files; LAST=${1:-3900}
ANDROID_HOME=$SDK ./gradlew --offline assembleRelease -PpgoRecord > ../build/android-pgo.log 2>&1 || { tail -20 ../build/android-pgo.log; exit 1; }
$ADB shell am force-stop org.outrun.android
$ADB install -r app/build/outputs/apk/release/app-release.apk | tail -1
$ADB shell rm -f $H/pgo.profraw
T=$(mktemp -d); printf 'script=400-403:A,520-523:RIGHT,640-643:RIGHT,760-763:A,880-883:A,1000-1003:A,1120-1123:A,1240-1243:A,1360-1363:A,1600-90000:ZR\n' > "$T/autoplay.txt"
printf 'OR2_TRACE=1\nOR2_HOST_HOLD_TIME=1\n' > "$T/env.txt"
$ADB push "$T/autoplay.txt" "$T/env.txt" $H/ > /dev/null
$ADB shell am start -n org.outrun.android/.OutRunActivity > /dev/null
i=0; while [ $i -lt 100 ]; do sleep 4; i=$((i+1))
  f=$($ADB shell "grep -a -oE '^\[trace\] frame [0-9]+' $H/outrun.log | tail -1" | awk '{print $3}'); [ "${f:-0}" -ge "$LAST" ] && break; done
sleep 11; $ADB shell am force-stop org.outrun.android
$ADB shell "rm -f $H/autoplay.txt; echo OR2_TRACE=1 > $H/env.txt"
$ADB pull $H/pgo.profraw "$T/" > /dev/null; $ADB shell rm -f $H/pgo.profraw
mkdir -p pgo; "$PROFDATA" merge -sparse "$T/pgo.profraw" -o pgo/cabinet.profdata; rm -r "$T"
echo "stopped at frame $f"; ls -la pgo/cabinet.profdata
