%global debug_package %{nil}
%global __strip /bin/true
%global __provides_exclude_from ^%{_libdir}/clickway2fast/.*$
%global __requires_exclude ^libwgpu_native\\.so.*$

Name:           clickway2fast
Version:        0.1.0
Release:        2%{?dist}
Summary:        Fast autoclicker for KDE Plasma 6 Wayland
License:        MIT
URL:            https://github.com/joe-magg/clickway2fast
BuildArch:      x86_64

Requires:       xdg-desktop-portal-kde
Requires:       xdg-desktop-portal
Requires:       systemd

%description
clickway2fast is a small autoclicker for KDE Plasma 6 on Wayland.
The global toggle shortcut is managed by KDE through the XDG GlobalShortcuts portal, and
mouse clicks are emitted by the tiny mouse-only helper (cw2f-helper) that never opens keyboard
or evdev devices.

%install
install -Dpm0755 %{projectdir}/target/clickway2fast %{buildroot}%{_bindir}/clickway2fast
install -Dpm0755 %{projectdir}/target/libwgpu_native.so %{buildroot}%{_libdir}/clickway2fast/libwgpu_native.so
mkdir -p %{buildroot}%{_libexecdir}
ln -s ../bin/clickway2fast %{buildroot}%{_libexecdir}/cw2f-helper
install -Dpm0644 %{projectdir}/packaging/clickway2fast.desktop %{buildroot}%{_datadir}/applications/io.github.joe-magg.clickway2fast.desktop
install -Dpm0644 %{projectdir}/packaging/clickway2fast.svg %{buildroot}%{_datadir}/icons/hicolor/scalable/apps/io.github.joe-magg.clickway2fast.svg
install -Dpm0644 %{projectdir}/packaging/clickway2fast.metainfo.xml %{buildroot}%{_metainfodir}/io.github.joe-magg.clickway2fast.metainfo.xml
install -Dpm0644 %{projectdir}/packaging/cw2f-helper.service %{buildroot}%{_unitdir}/cw2f-helper.service
install -Dpm0644 %{projectdir}/packaging/80-clickway2fast.preset %{buildroot}%{_presetdir}/80-clickway2fast.preset
install -Dpm0644 %{projectdir}/LICENSE %{buildroot}%{_datadir}/licenses/clickway2fast/LICENSE

%post
%systemd_post cw2f-helper.service
systemctl start cw2f-helper.service >/dev/null 2>&1 || :

%preun
%systemd_preun cw2f-helper.service

%postun
%systemd_postun_with_restart cw2f-helper.service

%files
%{_bindir}/clickway2fast
%{_libexecdir}/cw2f-helper
%{_libdir}/clickway2fast/libwgpu_native.so
%{_datadir}/applications/io.github.joe-magg.clickway2fast.desktop
%{_datadir}/icons/hicolor/scalable/apps/io.github.joe-magg.clickway2fast.svg
%{_metainfodir}/io.github.joe-magg.clickway2fast.metainfo.xml
%{_unitdir}/cw2f-helper.service
%{_presetdir}/80-clickway2fast.preset
%{_datadir}/licenses/clickway2fast/LICENSE

%changelog
* Mon Dec 28 2026 clickway2fast contributors - 0.1.0-2
- Fix cw2f-helper symlink target so the systemd service starts
* Mon Dec 28 2026 clickway2fast contributors - 0.1.0-1
- Initial KDE Plasma 6 package: GlobalShortcuts portal hotkeys + mouse-only cw2f-helper daemon
