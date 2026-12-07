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
- Uses VA-API hardware decoding (with zero-copy DMA-BUF on AMD/Intel) or lightweight CPU decode on NVIDIA so your GPU stays at idle clocks with minimal VRAM.
- Shares a single decoder across monitors playing the same video, with per-monitor fill modes, FPS caps, and live preview in settings.

## Installing

| Distro | Channel | Install |
| :--- | :--- | :--- |
| <img src="https://cdn.simpleicons.org/fedora/51A2DA" width="16" height="16" valign="middle" /> **Fedora** *(43, 44, 45, Rawhide)* | [COPR](https://copr.fedorainfracloud.org/coprs/jsh32/videopaper-plasma6/) / [Releases](https://github.com/JSH32/videopaper-plasma6/releases/latest) | `sudo dnf copr enable jsh32/videopaper-plasma6 && sudo dnf install videopaper-plasma6` |
| <img src="https://cdn.simpleicons.org/debian/A81D33" width="16" height="16" valign="middle" /> **Debian** *(Trixie)* | [APT](https://jsh32.github.io/videopaper-plasma6) / [Releases](https://github.com/JSH32/videopaper-plasma6/releases/latest) | `sudo sh -c 'echo "deb [trusted=yes] https://jsh32.github.io/videopaper-plasma6/apt/debian-trixie ./" > /etc/apt/sources.list.d/videopaper.list' && sudo apt update && sudo apt install videopaper-plasma6` |
| <img src="https://cdn.simpleicons.org/ubuntu/E95420" width="16" height="16" valign="middle" /> **Ubuntu** *(26.04)* | [APT](https://jsh32.github.io/videopaper-plasma6) / [Releases](https://github.com/JSH32/videopaper-plasma6/releases/latest) | `sudo sh -c 'echo "deb [trusted=yes] https://jsh32.github.io/videopaper-plasma6/apt/ubuntu-26.04 ./" > /etc/apt/sources.list.d/videopaper.list' && sudo apt update && sudo apt install videopaper-plasma6` |
| <img src="https://cdn.simpleicons.org/nixos/5277C3" width="16" height="16" valign="middle" /> **NixOS** | `flake.nix` | Add `github:JSH32/videopaper-plasma6` to flake inputs and `environment.systemPackages` |
| <img src="https://cdn.simpleicons.org/archlinux/1793D1" width="16" height="16" valign="middle" /> **Arch** | `packaging/PKGBUILD` | `git clone https://github.com/JSH32/videopaper-plasma6.git && cd videopaper-plasma6/packaging && makepkg -si` |

<details>
<summary>Building from source</summary>

#### Arch
```bash
git clone https://github.com/JSH32/videopaper-plasma6.git
cd videopaper-plasma6
sudo pacman -S cmake ninja extra-cmake-modules qt6-base qt6-declarative qt6-shadertools ffmpeg
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

#### Fedora
```bash
git clone https://github.com/JSH32/videopaper-plasma6.git
cd videopaper-plasma6
sudo dnf install cmake ninja-build gcc-c++ extra-cmake-modules \
  qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtshadertools ffmpeg-free-devel
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

#### Debian / Ubuntu
```bash
git clone https://github.com/JSH32/videopaper-plasma6.git
cd videopaper-plasma6
sudo apt install cmake ninja-build g++ pkg-config extra-cmake-modules \
  qt6-base-dev qt6-declarative-dev qt6-shader-baker libavcodec-dev libavformat-dev libavutil-dev libswscale-dev
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

</details>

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
- A small C++ `QQuickItem` (`libvideopaperplugin.so`) decodes frames via FFmpeg (`libavformat`, `libavcodec`) using VA-API hardware decoding on AMD/Intel GPUs (`Auto` mode) or CPU decoding on NVIDIA to keep CUDA/NVDEC out of `plasmashell`.
- When VA-API and Plasma's OpenGL context share the same GPU, frames import directly as zero-copy `EGLImage` DMA-BUFs. Otherwise, YUV420P and NV12 planes upload directly to the GPU and convert/scale in a Qt Quick fragment shader, skipping CPU `libswscale` on standard 8-bit video.
- Monitors playing the same video file share a single decoder and frame buffer, while keeping independent per-monitor pause and unload behavior.
- When `UnloadWhenPaused` is enabled and a monitor is covered, its GPU textures are released immediately, and once all monitors using a video are paused the decoder shuts down completely (resuming near the last PTS when uncovered).
- Because `plasmashell` loads the compiled QML plugin directly into its process, non-NixOS distros should build against the system's Qt 6 ABI rather than a Nix devShell.
