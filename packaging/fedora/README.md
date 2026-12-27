# The Fedora package of Freefall for KDE Plasma

One `.rpm` with the window (`clients/kde`), the Linux client and the brain. It
is for Fedora 45 or later, x86_64, Plasma 6.

## Install

```bash
sudo dnf install ./freefall-kde-*.x86_64.rpm
```

Then open **Freefall** from the application launcher. To remove it:
`sudo dnf remove freefall-kde`.

The same command installs a newer file over an older one. Quit Freefall first
(tray icon > Quit): a closed window stays in the tray, and opening Freefall
again would only show that old one.

### If you installed it from source before

Quit Freefall (tray icon > Quit), then remove the old one:

```bash
rm -f ~/.local/bin/freefall-kde ~/.local/share/applications/ai.freefall.app.desktop \
  ~/.local/share/icons/hicolor/scalable/apps/ai.freefall.app.svg
```

(`make kde-uninstall` in the Freefall folder does the same.) Without this,
Plasma keeps starting the old one, because `~/.local` comes before the package.

What you set stays, because both use the same places: settings in
`~/.config/freefall-kderc`, the key in KWallet, speech models in
`~/.freefall/models`, and shortcuts in System Settings.

## Build

On Fedora 45, from the last commit:

```bash
packaging/fedora/build-rpm.sh --deps
```

or in a container, which leaves the computer as it is:

```bash
podman run --rm -v "$PWD":/src:Z registry.fedoraproject.org/fedora:45 /src/packaging/fedora/build-rpm.sh --deps
```

The packages are in `.scratch/rpm/out/`. The source package holds every crate
and wheel, so it builds without a network, in `mock` or on Copr:
`mock -r fedora-45-x86_64 .scratch/rpm/out/*.src.rpm`.

After a change to the pins in `pyproject.toml`, run
`python3 scripts/dmg_brain.py lock`.

## Why an rpm

- The app uses Plasma's own services: global shortcuts that are held down,
  KWallet, the tray and windows above all others. In a Flatpak the first two
  would have to be rewritten for its portals.
- Qt and KDE Frameworks come from Fedora, so the app has the desktop's look
  and gets its security updates.

The brain's Python packages are the exception. They are the exact versions in
`pyproject.toml`, by hash, in the package's own folder. They run on Fedora's
`python3.13`, because the speech engine has no wheels for a later one.
