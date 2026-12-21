#!/bin/sh
# home.sh <RUN_X> <effects 0|1>: a fresh autoplay home with the cabinet's options, effects off or on.
S="$HOME/Library/Application Support/OutRunMac/Saves"; cd "$(dirname "$0")/../.."; H=build/autoplay-home$1
rm -rf $H; mkdir -p $H/SaveGame; cp "$S"/License1.dat "$S"/common.dat "$S"/rankings.dat "$S"/options.ini $H/SaveGame/; ln -s "$S/OR2006C2C.cache" $H/OR2006C2C.cache
python3 - $H/SaveGame/options.ini $2 <<'P'
import sys
p,e=sys.argv[1],sys.argv[2];kv={}
for l in open(p).read().splitlines():
    if '=' in l: k,v=l.split('=',1);kv[k]=v
kv.update(reflections=e,widescreen='0',resolution='640x480',antialiasing='off',glare=e,lens_flare=e,pixel_fog=e,particles=e,framerate='60',hd_textures='0',timer='0')
open(p,'w').write(''.join(f'{k}={v}\n' for k,v in kv.items()))
P
