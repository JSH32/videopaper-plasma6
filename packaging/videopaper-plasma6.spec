Name:           videopaper-plasma6
Version:        0.1.3
Release:        1%{?dist}
Summary:        Lightweight video wallpaper plugin for KDE Plasma 6

License:        MIT
URL:            https://github.com/JSH32/videopaper-plasma6
Source0:        %{url}/archive/refs/tags/v%{version}.tar.gz

BuildRequires:  cmake >= 3.24
BuildRequires:  ninja-build
BuildRequires:  gcc-c++
BuildRequires:  extra-cmake-modules
BuildRequires:  pkgconfig(libavcodec)
BuildRequires:  pkgconfig(libavformat)
BuildRequires:  pkgconfig(libavutil)
BuildRequires:  pkgconfig(libswscale)
%if 0%{?suse_version}
BuildRequires:  qt6-base-devel
BuildRequires:  qt6-declarative-devel
%else
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtdeclarative-devel
%endif

%description
A lightweight C++/QML video wallpaper plugin for KDE Plasma 6 desktops and
lockscreens. Decodes frames on the CPU via FFmpeg into a single reused
QSGTexture per monitor and unloads when covered by fullscreen or maximized
windows.

%prep
%autosetup -n %{name}-%{version}

%build
%cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
%cmake_build

%install
%cmake_install

%files
%license LICENSE
%doc README.md
%{_libdir}/qt6/qml/org/videopaper/plasma6/private/
%{_datadir}/plasma/wallpapers/org.videopaper.plasma6/

%changelog
* Sun Dec 06 2026 JSH32 <https://github.com/JSH32/videopaper-plasma6> - 0.1.3-1
- Fix Plasma 6.5 System Settings multi-monitor switching, screenGeometry fallback, and worker restart

* Sun Dec 06 2026 JSH32 <https://github.com/JSH32/videopaper-plasma6> - 0.1.2-1
- Fix sws_scale SIMD buffer overflow on non-aligned monitor widths

* Sun Dec 06 2026 JSH32 <https://github.com/JSH32/videopaper-plasma6> - 0.1.1-1
- Fix Plasma 6 Apply button wiring and refine wallpaper settings UI

* Sun Dec 06 2026 JSH32 <https://github.com/JSH32/videopaper-plasma6> - 0.1.0-1
- Initial release
