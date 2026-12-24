# Packs the ready-made tree (its own Qt included), so one package serves Fedora, RHEL 10 and openSUSE.
Name:           openstage
Version:        %{ver}
Release:        1
Summary:        Live performance host for musicians
License:        GPL-3.0-or-later
URL:            https://github.com/GeesmoKoK/openstage
AutoReqProv:    no
Requires:       hicolor-icon-theme %{needs}
%global debug_package %{nil}
%global __os_install_post %{nil}
%global _build_id_links none

%description
Plays software instruments and effects live, with patches, sets and screen controls, and opens .concert files.

%install
mkdir -p %{buildroot}/opt %{buildroot}/usr/bin %{buildroot}/usr/share/applications %{buildroot}/usr/share/icons/hicolor/256x256/apps
cp -a %{tree} %{buildroot}/opt/openstage
echo rpm > %{buildroot}/opt/openstage/package-type
ln -s /opt/openstage/bin/openstage %{buildroot}/usr/bin/openstage
cp %{src}/packaging/linux/openstage.desktop %{buildroot}/usr/share/applications/
cp %{src}/packaging/icon.png %{buildroot}/usr/share/icons/hicolor/256x256/apps/openstage.png

%files
/opt/openstage
/usr/bin/openstage
/usr/share/applications/openstage.desktop
/usr/share/icons/hicolor/256x256/apps/openstage.png
