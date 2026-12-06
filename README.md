<p align="center">
  <img src="assets/banner.svg" alt="videopaper" height="74" />
</p>

<p align="center">
  A lightweight video wallpaper plugin for KDE Plasma 6 desktops and lockscreens.
</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-647c90?style=flat-square" alt="MIT License" /></a>
</p>

<p align="center">
  <img src="assets/screenshot.png" alt="VideoPaper Plasma 6 settings" width="640" />
</p>

## Features

- Works on both your desktop and lockscreen through KDE's built-in settings.
- Automatically pauses and frees GPU memory when a fullscreen or maximized window covers the screen.
- Uses minimal VRAM and lets your GPU idle normally.
- Supports per-monitor videos, fill modes, FPS caps, and live preview in settings.

## Installing

### Fedora
```bash
git clone https://github.com/JSH32/videopaper-plasma6.git
cd videopaper-plasma6
sudo dnf install cmake ninja-build gcc-c++ extra-cmake-modules \
  qt6-qtbase-devel qt6-qtdeclarative-devel ffmpeg-free-devel
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

### Arch
```bash
git clone https://github.com/JSH32/videopaper-plasma6.git
cd videopaper-plasma6
sudo pacman -S cmake ninja extra-cmake-modules qt6-base qt6-declarative ffmpeg
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

### Debian / Ubuntu
```bash
git clone https://github.com/JSH32/videopaper-plasma6.git
cd videopaper-plasma6
sudo apt install cmake ninja-build g++ pkg-config extra-cmake-modules \
  qt6-base-dev qt6-declarative-dev libavcodec-dev libavformat-dev libavutil-dev libswscale-dev
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

### NixOS
Add `github:JSH32/videopaper-plasma6` to your flake inputs and include `inputs.videopaper-plasma6.packages.${pkgs.system}.default` in `environment.systemPackages`.

## Usage

1. Restart Plasma (or log out and back in):
   ```bash
   systemctl --user restart plasma-plasmashell
   ```
2. **Desktop:** Right-click the desktop → **Configure Desktop and Wallpaper** → set Wallpaper Type to **VideoPaper**.
3. **Lockscreen:** Open **System Settings → Screen Locking → Configure Appearance** → set Wallpaper Type to **VideoPaper**.

## Technical Details

Most Plasma video wallpaper plugins are written in pure QML on top of `Qt6 Multimedia`. On NVIDIA Wayland, Qt6 Multimedia's FFmpeg backend opens CUDA/NVDEC hardware-decode contexts inside `plasmashell` and `kscreenlocker_greet`, which frequently leaks VRAM over long sessions, keeps the GPU out of P8 idle, and can hang `kscreenlocker_greet` on unlock.

`videopaper-plasma6` avoids `Qt6 Multimedia` entirely:
- A small C++ `QQuickItem` (`libvideopaperplugin.so`) decodes frames on the CPU via FFmpeg (`libavformat`, `libavcodec`, `libswscale`) with 2 threads per monitor, scaling down to the monitor's pixel dimensions before upload.
- Frames are uploaded to a single reused opaque `QSGTexture` owned by a `QSGSimpleTextureNode`, so GPU memory stays fixed to one frame per active monitor.
- When `UnloadWhenPaused` is enabled and a monitor is covered, the worker thread stops and the texture is released (resuming near the last PTS when uncovered).
- Because `plasmashell` loads the compiled QML plugin directly into its process, non-NixOS distros should build against the system's Qt 6 ABI rather than a Nix devShell.
