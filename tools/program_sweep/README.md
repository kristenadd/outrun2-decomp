# Recording Android's shader list on the Mac

The GLES device (`ps5/source/gl_d3d9.cpp`) compiles the programs of
`android/app/src/main/assets/shader_list.txt` behind the loading screens (START's map, the
OutRun2SP menus'), so a race doesn't stop to compile. A list line names the D3D9 shader pieces
the game stitched together, not the driver's binary, so any device can record it:
`OR2_RECORD_PROGRAMS=<file>` makes the shared device (`PcSoftD3D9Device::record_gles_program`)
append the line the GLES device would build for each draw.

These scripts drive the Mac game with autoplay (`tools/autoplay_shots.py`), unthrottled
(`OR2_HOST_UNTHROTTLED=1`: no vsync, the game clock at 1/60 s per frame) and with the race clock
held, in their own homes (`build/autoplay-home<X>`, copies of your saves), each with effects off
and on (`home.sh`). Four game windows open; don't type into them. Run from the repository root:

    sh tools/program_sweep/stages.sh    # OutRun2 / OutRun2SP 15 stages (~10 min)
    sh tools/program_sweep/modes.sh     # Heart Attack, the request courses, Flagman 1's missions
    sh tools/program_sweep/endings.sh   # showroom, Time Attack Goal A, goal endings A..E
    sh tools/program_sweep/cars.sh      # every car in every class: START and ~10 s of driving
    sh tools/program_sweep/merge.sh     # build/programs/*.txt -> the APK's list

Results on 2026-12-20: 155 programs. The two 15-stage courses gave almost all of them; the other
modes added 16; every car uses the same programs; effects on add 76.
