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

- **OpenRouter, while you talk** uses the key you saved. Your voice goes to
  OpenRouter as you speak, and your words appear in the sign (Voxtral Mini
  Transcribe Realtime, $0.008 a minute). OpenRouter's live audio is new and not
  on for every account. When it is refused or late, the recording goes to
  Whisper instead, in a pause or when you let go, so a request still works. OpenRouter holds $0.50
  of your credit while a live connection is open; Freefall closes an unused one
  after 4 minutes.
- **Whisper on this computer** downloads a model once (250 MB, or 1.1 GB for
  the more accurate one). Recordings stay here. The first request after a start
  waits while the model loads.

The microphone is open only while you hold the key or the button, for at most
two minutes, and a sign with a level bar is above all windows for that long.
Start talking when it says **Listening**: before that, the microphone is still
turning on. While you talk, Freefall already connects and opens the screen.

**Prepare the first step while I talk** (on; in the settings) saves the time
the model needs. When you pause after a request spoken with Meta+Shift+Space,
the model gets your screen and your words so far, before you let go. Its answer
only waits: nothing is clicked, typed, opened or shown until you let go. It is
used if those were all your words and the screen still looks the same, and
thrown away if not. So a request can use up to two more model calls. With this
off, nothing of the screen is sent before you let go.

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
consent, opens the screen and sends back the steps. `Recorder` holds a push to
talk recording in memory and `ClientRun` passes it on; the brain transcribes it. The QML in `src/qml` shows
them. `FREEFALL_BRAIN` and `FREEFALL_CLIENT` point the app at another brain or
client.

Tests, without a desktop, a network or a key: `make kde && make test-kde`.
