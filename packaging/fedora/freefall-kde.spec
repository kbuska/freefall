# Freefall for KDE Plasma: the window, the Linux client and the brain in one
# package. build-rpm.sh fills in `snapshot` and makes the three sources; the
# build itself needs no network. README.md has the steps.
%global snapshot %{nil}

%global python /usr/bin/python3.13
%global private %{_libdir}/freefall
%global helpers %{_libexecdir}/freefall

# The brain's dependencies are prebuilt wheels, pinned by hash. Their libraries
# are private: they are not offered to other packages, not looked for in
# Fedora, and not changed after pip wrote them.
%global __provides_exclude_from ^%{private}/.*$
%global __requires_exclude_from ^%{private}/.*$
%global __brp_strip %{nil}
%global __brp_strip_comment_note %{nil}
%global __brp_strip_static_archive %{nil}
%global __brp_mangle_shebangs_exclude_from ^%{private}/
%global _build_id_links none
%global debug_package %{nil}
%global source_date_epoch_from_changelog 0

Name:           freefall-kde
Version:        0.3.1%{snapshot}
Release:        1%{?dist}
Summary:        Screen assistant for KDE Plasma, with any model

# Freefall is MIT. The licenses of what is bundled are in the package too: the
# wheels' in %%{private}/python/*.dist-info, the crates' in %%{_licensedir}.
License:        MIT
URL:            https://github.com/kbuska/freefall
Source0:        freefall-%{version}.tar.gz
Source1:        freefall-crates-%{version}.tar.xz
Source2:        freefall-wheels-%{version}.tar

# The wheels are for this one.
ExclusiveArch:  x86_64

BuildRequires:  cargo
BuildRequires:  clang-devel
BuildRequires:  cmake
BuildRequires:  desktop-file-utils
BuildRequires:  extra-cmake-modules
BuildRequires:  gcc-c++
BuildRequires:  libappstream-glib
BuildRequires:  ninja-build
BuildRequires:  pkgconfig(libpipewire-0.3)
BuildRequires:  python3.13-devel
BuildRequires:  cmake(KF6Config)
BuildRequires:  cmake(KF6CoreAddons)
BuildRequires:  cmake(KF6DBusAddons)
BuildRequires:  cmake(KF6GlobalAccel)
BuildRequires:  cmake(KF6I18n)
BuildRequires:  cmake(KF6IconThemes)
BuildRequires:  cmake(KF6Kirigami)
BuildRequires:  cmake(KF6StatusNotifierItem)
BuildRequires:  cmake(KF6Wallet)
BuildRequires:  cmake(KF6WindowSystem)
BuildRequires:  cmake(LayerShellQt)
BuildRequires:  cmake(Qt6Multimedia)
BuildRequires:  cmake(Qt6Quick)

Requires:       hicolor-icon-theme
# onnxruntime, which Whisper on this computer runs on, has wheels up to 3.13.
Requires:       python3.13
# Loaded by QML and D-Bus, so rpm does not find them itself.
Requires:       kf6-kirigami%{?_isa}
Requires:       kf6-qqc2-desktop-style%{?_isa}
Requires:       xdg-desktop-portal-kde
Recommends:     kf6-kwallet

%description
Type or say what you want. Freefall looks at your screen with the model you
picked, lists the steps it would take and, when you turn that on, clicks and
types for you.

It works with OpenRouter and with models on this computer (Ollama, LM Studio,
vLLM). Your key is kept in KWallet.

%prep
%autosetup -n freefall-%{version}
tar -xf %{SOURCE1} -C clients
mkdir wheels
tar -xf %{SOURCE2} -C wheels
mkdir -p clients/.cargo
cat > clients/.cargo/config.toml <<'TOML'
[source.crates-io]
replace-with = "vendored"
[source.vendored]
directory = "vendor"
TOML

%build
# From its own folder, where cargo reads .cargo/config.toml. Fedora's flags keep
# debug information, which is 50 MB here; the last flag wins.
(cd clients && RUSTFLAGS="%{build_rustflags} -Cdebuginfo=0 -Cstrip=symbols" \
    cargo build --locked --offline --release -p freefall-linux --features freefall-linux/pipewire)
# The license files of every crate that is compiled into the client.
mkdir crate-licenses
(cd clients && cargo tree --locked --offline -p freefall-linux --features freefall-linux/pipewire \
    -e normal --target x86_64-unknown-linux-gnu --prefix none -f '{p}|{l}') | sed 's/ (\*)$//' | sort -u |
while IFS='|' read -r package license; do
    name=$(echo "$package" | cut -d' ' -f1)
    [ -d "clients/vendor/$name" ] || continue # one of ours
    echo "$package: $license" >> crate-licenses/CRATES
    find "clients/vendor/$name" -maxdepth 1 -type f \( -iname 'license*' -o -iname 'copying*' -o -iname 'notice*' \) |
    while read -r file; do
        cp "$file" "crate-licenses/$name-$(basename "$file")"
    done
done

%{python} -m venv build-python
build-python/bin/python -I -m pip install --no-index --find-links wheels --require-hashes --no-deps \
    --only-binary :all: --no-compile --target brain -r scripts/brain-lock-linux.txt
rm -rf brain/bin
PYTHONPATH="$PWD/brain" build-python/bin/python -m pip install --no-index --no-build-isolation --no-deps \
    --no-compile --target brain .
# What only the build and the packages' own tests needed, and where the build was.
find brain -type d -name tests -prune -exec rm -rf {} +
rm -rf brain/setuptools brain/setuptools-*.dist-info brain/_distutils_hack brain/distutils-precedence.pth brain/bin
rm -f brain/freefall-*.dist-info/direct_url.json
sed -i '/direct_url\.json/d' brain/freefall-*.dist-info/RECORD

# QML compiled ahead of time uses Qt's private API, which ties the package to one
# Qt version: Fedora's next Qt could not be installed beside it.
%cmake -S clients/kde -G Ninja -DQT_QML_NO_CACHEGEN=ON \
    -DFREEFALL_BRAIN=%{helpers}/freefall-brain \
    -DFREEFALL_CLIENT=%{helpers}/freefall-linux
%cmake_build

%install
DESTDIR=%{buildroot} cmake --install %{_vpath_builddir} --strip
install -Dpm 0755 clients/target/release/freefall-linux %{buildroot}%{helpers}/freefall-linux
install -Dpm 0755 packaging/fedora/freefall-brain.in %{buildroot}%{helpers}/freefall-brain
sed -i 's|@PYTHON@|%{python}|; s|@BRAIN@|%{private}/python|' %{buildroot}%{helpers}/freefall-brain
mkdir -p %{buildroot}%{private}
cp -a brain %{buildroot}%{private}/python
# The folder is read-only for users, so its .pyc files are made here.
%{python} -I -m compileall -q -j 0 --invalidation-mode unchecked-hash \
    -s %{buildroot} -p / %{buildroot}%{private}/python
install -Dpm 0644 packaging/fedora/ai.freefall.app.metainfo.xml \
    %{buildroot}%{_metainfodir}/ai.freefall.app.metainfo.xml

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/ai.freefall.app.desktop
appstream-util validate-relax --nonet %{buildroot}%{_metainfodir}/ai.freefall.app.metainfo.xml
QT_QPA_PLATFORM=offscreen %ctest
# Every wheel loads on this Fedora, and nothing came from outside the package.
%{python} -IB -c 'import sys; sys.path.insert(0, "%{buildroot}%{private}/python"); import cryptography.fernet, mcp, mss, numpy, onnx_asr, onnxruntime, PIL.Image, pydantic_core, freefall.cli, freefall.server'

%files
%license LICENSE crate-licenses
%doc clients/kde/README.md
%{_bindir}/freefall-kde
%{_datadir}/applications/ai.freefall.app.desktop
%{_datadir}/icons/hicolor/scalable/apps/ai.freefall.app.svg
%{_metainfodir}/ai.freefall.app.metainfo.xml
%{helpers}/
%{private}/

%changelog
