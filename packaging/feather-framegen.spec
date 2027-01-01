Name:           feather-framegen
Version:        0.4.0
Release:        1%{?dist}
Summary:        Frame generation and lower resolutions for games
License:        MIT
URL:            https://github.com/WesleyVanNeck/feather-framegen
Source0:        %{url}/archive/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  gcc
BuildRequires:  meson >= 0.56
BuildRequires:  pkgconfig(egl)
BuildRequires:  pkgconfig(glesv2)
BuildRequires:  pkgconfig(vulkan)
BuildRequires:  pkgconfig(x11)
BuildRequires:  desktop-file-utils
# the tests draw, on Mesa's software drivers
BuildRequires:  mesa-dri-drivers
BuildRequires:  mesa-vulkan-drivers

Requires:       python3-gobject
Requires:       gtk4
Requires:       libadwaita
Requires:       hicolor-icon-theme
Requires:       vulkan-loader%{?_isa}
# for --res
Requires:       xorg-x11-server-Xwayland
Requires:       xorg-x11-xauth
Requires:       xrandr

%description
Feather adds frames to Vulkan games, with a layer that works in the game itself,
and runs games on a screen of a lower resolution, shown enlarged. It has a
window, and a command for Steam's launch options.

%package        libs
Summary:        Feather's frame generation and upscaling libraries

%description    libs
Light frame generation and upscaling on OpenGL ES 3 and on Vulkan.

%package        devel
Summary:        Development files for Feather's libraries
Requires:       %{name}-libs%{?_isa} = %{version}-%{release}

%description    devel
Headers and pkg-config files for libfeather and libfeather-vk.

%prep
%autosetup

%build
%meson -Dapp=true -Dgles=enabled -Dvulkan=enabled
%meson_build

%install
%meson_install

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/org.feather.Feather.desktop
export LIBGL_ALWAYS_SOFTWARE=1 EGL_PLATFORM=surfaceless
%meson_test

%files
%license LICENSE
%doc README.md
%{_bindir}/%{name}
%{_libexecdir}/feather-wm
%{_libdir}/libfeather-layer.so
%{_datadir}/vulkan/implicit_layer.d/feather_layer.json
%{_datadir}/applications/org.feather.Feather.desktop
%{_datadir}/icons/hicolor/scalable/apps/org.feather.Feather.svg

%files libs
%license LICENSE
%{_libdir}/libfeather.so.0*
%{_libdir}/libfeather-vk.so.0*

%files devel
%{_includedir}/feather.h
%{_includedir}/feather_vk.h
%{_libdir}/libfeather.so
%{_libdir}/libfeather-vk.so
%{_libdir}/pkgconfig/feather.pc
%{_libdir}/pkgconfig/feather-vk.pc

%changelog
* Fri Jan 01 2027 Feather contributors <noreply@github.com> - 0.4.0-1
- Switches for single apps, Steam games and every Vulkan game

* Fri Jan 01 2027 Feather contributors <noreply@github.com> - 0.3.0-1
- First package
