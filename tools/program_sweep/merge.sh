#!/bin/sh
# Merges the sweep's lists (build/programs/*.txt) into the APK's shader_list.txt, keeping its comment lines.
cd "$(dirname "$0")/../.."
F=android/app/src/main/assets/shader_list.txt
{ grep '^#' "$F"; cat build/programs/*.txt | sort -u; } > build/shader_list.new && mv build/shader_list.new "$F"
echo "$(grep -vc '^#' "$F") programs in $F"
