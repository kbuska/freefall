# Freefall for KDE Plasma

A window and a tray icon for Freefall on Plasma 6. You type or say what you
want, Freefall looks at your screen with the model you picked, and lists the steps
it would take. Turn on **Click and type for me** and it does them.

- **Models:** any OpenRouter model that reads images, or a model on this
  computer through Ollama, LM Studio or vLLM. A demo needs neither.
- **Your key** is kept in KWallet, never in a file. Without a wallet it is
  kept in memory until you quit.
- **Voice:** hold Meta+Shift+Space or the microphone button, talk, let go. Off
  until you pick where Whisper runs.
- **Before your screen is opened**, a card names who will get it. Freefall
  asks again when someone new is on the list.
- **Stop:** the Stop button, the tray menu, or Meta+Shift+Esc.
- **Open:** Ctrl+Alt+Space. All shortcuts are in System Settings > Shortcuts.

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

## Pointing and drawing

Freefall's window hides for every request, also with the switch off: it would
cover what you ask about. It comes back at the end, unless the answer is above
your windows (after the shortcut, or when something is drawn).

Ask "where is ..." or "how do I ..." and the model can mark the place: boxes,
circles, arrows, numbered steps, labels and ink, over all windows. Clicks and
keys go through them. They go away with the answer above your windows, with your
next request, or with Meta+Shift+Esc. While Freefall clicks and types, each one fades after 6 seconds.

The marks are in the pictures the model gets, so it can check them. Freefall
can't tell where password fields are on a full screen, so a mark can cover one.

## Talking

Pick one in the settings under **Voice**:

- **Whisper through OpenRouter** uses the key you saved. Each recording goes
  to OpenRouter.
- **Whisper on this computer** downloads a model once (250 MB, or 1.1 GB for
  the more accurate one). Recordings stay here. The first request after a start
  waits while the model loads.

The microphone is open only while you hold the key or the button, for at most
two minutes, and a sign with a level bar is above all windows for that long.
Start talking when it says **Listening**: before that, the microphone is still
turning on. While you talk, Freefall already connects and opens the screen, but
sends nothing of it before you let go.
Recordings are never written to disk. The stop key throws one away. What
Freefall heard appears in the window as your request; with **Click and type for
me** on, it acts on it at once.

**The answer** to a request spoken with Meta+Shift+Space appears above your
windows, and so does one with drawings. It never takes the keyboard, and goes away by itself unless the
pointer is on it; its buttons open Freefall's window or close it. Other
answers to typed requests are in the window.

**You speak** in the settings starts as your system's language. Without a
language, Whisper guesses one for every recording and is often wrong for a
short one. If words go missing, hover over the last line of a request: it says
how much the microphone missed and how long each part took.

## Install from source on Fedora KDE

```bash
sudo dnf install gcc-c++ cmake ninja-build extra-cmake-modules cargo clang-devel pipewire-devel uv \
  qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtmultimedia-devel \
  'cmake(LayerShellQt)' 'cmake(KF6Config)' 'cmake(KF6CoreAddons)' 'cmake(KF6DBusAddons)' 'cmake(KF6GlobalAccel)' \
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
   See "A model on this computer" below.
3. With **Click and type for me** off, ask for something on your screen.
   Accept the card, then pick the screen in Plasma's own dialog. Turn on its
   option to allow this without asking next time.

## A model on this computer

Freefall sets up [Holo 3.1](https://huggingface.co/Hcompany/Holo-3.1-4B) by H
Company (Apache 2.0), a small model trained to find controls on a screen. It
runs in Ollama 0.30 or later:

```bash
curl -fsSL https://ollama.com/install.sh | sh
```

Then pick **This computer** in the settings and **Download** under Holo. The
same from a terminal, in this folder:

```bash
.venv/bin/freefall local-model install                             # 4B, 3.4 GB
.venv/bin/freefall local-model install ollama:holo3.1-freefall:9b  # 9B, 6.3 GB
```

- `ollama ps`, right after a request, must say `100% GPU`. If it does not, the
  model does not fit the graphics card or the NVIDIA driver is missing, and
  each step takes many times longer.
- Ollama unloads a model after 5 minutes. The next request waits for it to load.
- Holo names the control it wants, and Freefall asks it where that is. Other
  models give the position at once, but the small ones often give a wrong one.
- Whisper on this computer runs on the processor, so it does not take memory
  from the model on the graphics card.

## Known limits

- When it only plans, Freefall's own window is in the picture it sends. Keep it
  off what you are asking about.
- On Wayland, password manager windows are **not** hidden from the picture.
  Close them first.
- Local models get a smaller screenshot (at most 1280 px wide), because a
  larger one can take minutes on a small graphics card. Holo gets the full
  size (at most 1920 px): with less it misses small controls.
- Holo is good at one clear step ("choose Dark Style"). It is weak at working
  out several steps by itself. Pointing and drawing with it are not tested.
- `OLLAMA_API_KEY` and other keys in your shell are not used: only the key
  saved in the app reaches the brain.

## How it fits together

`Engine` starts the brain (`freefall serve`) on a free loopback port with one
key and a fresh owner token. For each request `ClientRun` starts
`freefall-linux app` (`../README.md`, "For desktop apps"), which asks for
consent, opens the screen and sends back the steps. `Recorder` holds a push to
talk recording in memory and `ClientRun` passes it on; the brain transcribes it. The QML in `src/qml` shows
them. `FREEFALL_BRAIN` and `FREEFALL_CLIENT` point the app at another brain or
client.

Tests, without a desktop, a network or a key: `make kde && make test-kde`.
