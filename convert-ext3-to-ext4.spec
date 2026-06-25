Name:           convert-ext3-to-ext4
Version:        %{version}
Release:        1%{?dist}
Summary:        Convert EXT3 file systems to EXT4 in ReaR rescue mode

License:        GPLv3+
URL:            https://github.com/gdha/convert-ext3-to-ext4
Source0:        %{name}-%{version}.tar.gz

BuildRequires:  gcc
BuildRequires:  make

%global debug_package %{nil}

%description
A utility to convert all available EXT3 file systems to EXT4 type,
including the boot device. Designed to run as root in ReaR rescue mode
after executing 'rear -v mountonly'.

%prep
%setup -q

%build
make %{?_smp_mflags}

%install
rm -rf %{buildroot}
make install DESTDIR=%{buildroot}

%files
%defattr(-,root,root,-)
%doc README.md
/usr/sbin/convert-ext3-to-ext4
%{_mandir}/man8/convert-ext3-to-ext4.8*

%changelog
* Thu May 21 2026 Gratien D'haese <gratien.dhaese@gmail.com> - 2.1-1
- C rewrite of the original shell script
- Added ANSI color output for ext3 warnings
- Initial RPM packaging
