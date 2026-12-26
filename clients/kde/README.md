# Freefall for KDE Plasma

A window and a tray icon for Freefall on Plasma 6. You type what you want,
Freefall looks at your screen with the model you picked, and lists the steps
it would take. Turn on **Click and type for me** and it does them.

- **Models:** any OpenRouter model that reads images, or a model on this
  computer through Ollama, LM Studio or vLLM. A demo needs neither.
- **Your key** is kept in KWallet, never in a file. Without a wallet it is
  kept in memory until you quit.
- **Before your screen is opened**, a card names who will get it. Freefall
  asks again when someone new is on the list.
- **Stop:** the Stop button, the tray menu, or Meta+Shift+Esc.
- **Open:** Ctrl+Alt+Space. Both shortcuts are in System Settings > Shortcuts.

## Clicking and typing

The switch is off every time Freefall starts. While it is on:

- Freefall's window hides while it works, and comes back for a question and at
  the end. **Meta+Shift+Esc stops it** at any time. Without a key for that,
  the switch stays off.
- Plasma asks once for the screen **and** for control of the mouse and
  keyboard.
- It asks before risky steps, and before it types or presses Return, because
  it can't tell whether a field is a password field. **Allow Typing for This
  Request** covers plain text until the request ends; Return still asks.
- `open` starts apps from the application launcher, folders and web links.
- On Wayland, using your own mouse does not interrupt it. Use the stop key.

## Install from source on Fedora KDE

```bash
sudo dnf install gcc-c++ cmake ninja-build extra-cmake-modules cargo clang-devel pipewire-devel uv \
  qt6-qtbase-devel qt6-qtdeclarative-devel \
  'cmake(KF6Config)' 'cmake(KF6CoreAddons)' 'cmake(KF6DBusAddons)' 'cmake(KF6GlobalAccel)' \
  'cmake(KF6I18n)' 'cmake(KF6IconThemes)' 'cmake(KF6Kirigami)' 'cmake(KF6StatusNotifierItem)' \
  'cmake(KF6Wallet)' 'cmake(KF6WindowSystem)'
make kde-install
```

Then open Freefall from the application launcher. It uses the brain and the
client in this folder, so keep the folder where it is (or run `make
kde-install` again after moving it). It needs Qt 6.6 and KDE Frameworks 6.8
or later.

To remove it: `xargs rm < clients/kde/build/install_manifest.txt`.

## First run

1. Open the settings (the model's name at the top right) and pick **Demo**.
   Ask for anything: it plays a fixed script on a simulated screen.
2. Pick **OpenRouter** and paste your key, or **This computer** and a model.
   Ollama needs a model that reads images. For a graphics card with 8 GB,
   `ollama pull qwen3-vl:4b` (3.3 GB) fits.
3. With **Click and type for me** off, ask for something on your screen.
   Accept the card, then pick the screen in Plasma's own dialog. Turn on its
   option to allow this without asking next time.

## Known limits

- When it only plans, Freefall's own window is in the picture it sends. Keep it
  off what you are asking about.
- On Wayland, password manager windows are **not** hidden from the picture.
  Close them first.
- Local models get a smaller screenshot (at most 1280 px wide), because a
  larger one can take minutes on a small graphics card.
- `OLLAMA_API_KEY` and other keys in your shell are not used: only the key
  saved in the app reaches the brain.

## How it fits together

`Engine` starts the brain (`freefall serve`) on a free loopback port with one
key and a fresh owner token. For each request `ClientRun` starts
`freefall-linux app` (`../README.md`, "For desktop apps"), which asks for
consent, opens the screen and sends back the steps. The QML in `src/qml` shows
them. `FREEFALL_BRAIN` and `FREEFALL_CLIENT` point the app at another brain or
client.

Tests, without a desktop, a network or a key: `make kde && make test-kde`.
