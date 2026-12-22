# Installing OutRun 2006 Coast 2 Coast on Apple Vision Pro

A native Apple Vision Pro port of the PC version of OutRun 2006 Coast 2 Coast, in one resizable window drawn in stereoscopic 3D. It is a decompilation still in progress, inspired by [OutRun2006Tweaks](https://github.com/emoose/OutRun2006Tweaks).

## Requirements

- A Mac with Xcode, its visionOS platform (Xcode > Settings > Components) and its command line tools
- [Homebrew](https://brew.sh), for CMake (step 1 of Build), and Python 3
- Apple Vision Pro on visionOS 2.0 or later
- An Apple ID added to Xcode (a free developer account works; the app then needs re-signing every 7 days)
- An Xbox, PlayStation or MFi game controller. The game has no hand or keyboard controls
- Your own Steam copy of OutRun 2006 Coast 2 Coast for PC, and its game files (see Game files)

## Game files

You need to supply your own game files, legally obtained from a copy you own. This repository contains none.

- **What's required:** the whole game folder of the Steam version, about 1 GB, including `OR2006C2C.EXE`. The app checks that file at first launch.
- **Where it goes:** the app's **OutRun** folder on the headset, after you install the app (see Install on Apple Vision Pro).
- **Layout:** `OR2006C2C.EXE` sits beside `Cars`, `Scripts`, `Sound`, `Sprite`, `Stage` and `Text`. They can be directly in **OutRun** or one folder down, such as `OutRun/Outrun2006 Coast 2 Coast/`. Any deeper and the app won't find them.

## Build

Start from a checkout of this repository and run these in Terminal from its root.

1. Install CMake if you don't have it:

   ```
   brew install cmake
   ```

2. Build the libraries for the headset (SDL2, Ogg, Vorbis and FFmpeg). The script downloads the versions pinned in `mac/tools/dependencies.lock` and checks each one's SHA-256:

   ```
   sh ios/tools/build-dependencies.sh xros
   ```

3. Create the Xcode project with your Apple developer team ID and a bundle identifier of your own:

   ```
   cmake --preset visionos-device -DOR2_VISIONOS_TEAM=ABCDE12345 -DOR2_VISIONOS_BUNDLE_ID=com.example.outrun
   ```

4. Open the Xcode project that step 3 creates in `build/visionos-device/`, and choose the **OutRunVision** scheme.

## Install on Apple Vision Pro

1. On the headset, turn on Developer Mode in **Settings > Privacy & Security**, and pair it with Xcode if you haven't already.
2. In Xcode, choose your Vision Pro as the run destination and press **Run**.
3. If the headset says the developer isn't trusted, trust your profile in **Settings > General > VPN & Device Management**, then open the app again.
4. Open the app once. It shows "Game files not found".
5. In the **Files** app on the headset, go to **On My Apple Vision Pro > OutRun** and copy your game folder there from iCloud Drive or AirDrop. The game starts by itself once the files are in place.
6. Pair your controller in **Settings > Bluetooth**.

After the first install, open the app from its icon. Starting it from Xcode attaches the debugger, which can slow the game down.

## Controls and known issues

- The controller drives the window you are looking at.
- **Options > Settings** in the game has 3D Depth (Off, or 1 to 5), a 4:3 or 16:9 picture, and 60 or 90 frames per second.
- The port isn't finished. Some menus and visual effects are wrong, and Clarissa mode is incomplete.
- The game plays in a window. There is no immersive mode.
- High-resolution texture packs use a lot of memory. If the app runs out, set `hd_textures=1` as the [README](README.md) describes.
