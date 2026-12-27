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

The switch is off every time Freefall starts. A request then ends with the
plan and two buttons: **Do It** clicks and types for that request only, **Do It
and Turn On Clicking** also turns the switch on. The switch is in the tray menu
too, and the sign you see while you talk says which of the two you will get.
While it is on:

- Freefall's window hides while it works, and comes back for a question and at
  the end. **Meta+Shift+Esc stops it** at any time. Without a key for that,
  the switch stays off.
- Plasma asks once for the screen **and** for control of the mouse and
  keyboard.
- It asks before risky steps and before it presses Return. It types without
  asking when the app says that the field with the focus is an ordinary text
  field. It asks when that is a password field or the app doesn't say; **Allow
  Typing for This Request** then covers plain text until the request ends.
  Firefox says so only when it was opened after Freefall first clicked or
  typed; Chrome and Chromium don't, so there it asks.
- `open` starts apps from the application launcher, folders and web links.
- On Wayland, using your own mouse does not interrupt it. Use the stop key.

## Pointing and drawing

Freefall's window hides for every request, also with the switch off: it would
cover what you ask about. It comes back at the end, unless the answer is above
your windows (after the shortcut, or when something is drawn).

**Keep open** at the top of the window leaves it open instead, so you can watch
each step. It needs Plasma 6.6 or newer on Wayland, which leaves the window out
of the picture the model gets. While Freefall clicks and types, the window stays
above the others and clicks go through it, yours too: use the stop key. What it
covers can still be what Freefall points at, so put it to the side or on another
monitor. If Plasma can't do this, the window hides as before.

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
two minutes, or in hands-free listening, and a sign with a level bar is above all windows for that long.
Start talking when it says **Listening**: before that, the microphone is still
turning on. A Bluetooth headset can take a few seconds to change to its
microphone; the laptop's own microphone starts at once. While you talk, Freefall already connects and opens the screen.

**Prepare the first step while I talk** (on; in the settings) saves the time
the model needs. When you pause after a request spoken with Meta+Shift+Space or
hands-free, the model gets your screen and your words so far, before you let go.
Its answer only waits: nothing is clicked, typed, opened or shown until you let
go, or until the longer pause that ends a hands-free request. It is used if
those were all your words and the screen still looks the same, and thrown away
if not. So a request can use up to two more model calls. With this off, nothing
of the screen is sent before you let go.

**Hands-free:** tap the key or the button instead of holding it, and Freefall
keeps listening. Say what you want and pause for a second: it does that, then
listens for the next one. Tap again, press the stop key or say "stop listening"
to end it. It also ends after three minutes without talk. It can't tell your
voice from others, or from a video, so think of that when **Click and type for
me** is on. With voice through OpenRouter, everything it takes for talk goes
there, while it is said.

**Follow-ups:** Freefall remembers your last six requests and how they went for
half an hour, so "now close it" or "the second one" makes sense. They go to the
model with your next request, are never written to disk, and are forgotten when
you clear the window, change the model or quit.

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

## Install on Fedora KDE

With the package, `sudo dnf install ./freefall-kde-*.x86_64.rpm` is all.
[packaging/fedora](../../packaging/fedora/README.md) says how to build one, and
how to move to it from an install from source.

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

The brain runs on Python 3.12 or 3.13 in the `.venv` folder, because Whisper on
this computer has no engine for newer versions. If Fedora's own Python is
newer, `make kde-install` lets uv download the right one, and it makes an older
`.venv` again when its version does not fit.

With several monitors, Freefall looks at the one your mouse is on when you ask,
and draws there. Without **Click and type for me**, Plasma asks once which
monitors to share: tick all of them. **Choose monitors again** in the settings
brings that question back.

When something goes wrong, `~/.local/state/freefall/freefall-kde.log` says what
the engine printed and how each request went. It stays on your computer, and
has no keys, pictures, recordings or words you said.

To remove it: `make kde-uninstall`. Settings and the saved key stay.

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

- On Wayland, password manager windows are **not** hidden from the picture.
  Close them first.
- A local model that is too big for the graphics card runs partly on the
  processor and is slow. The settings mark such models and list them last, and
  Freefall says so once after loading one. "Loading the model into memory"
  means Ollama is still reading it from the disk.
- Local models get a smaller screenshot (at most 1280 px wide), because a
  larger one can take minutes on a small graphics card. Holo gets the full
  size (at most 1920 px): with less it misses small controls.
- Holo is good at one clear step ("choose Dark Style"). It is weak at working
  out several steps by itself, and at a request that leans on the one before
  it ("now turn it on"): name the control instead. Asked where something is, it
  draws a box around it, usually with no written answer.
- `OLLAMA_API_KEY` and other keys in your shell are not used: only the key
  saved in the app reaches the brain.

## How it fits together

`Engine` starts the brain (`freefall serve`) on a free loopback port with one
key and a fresh owner token. It starts with the app, if that asks you nothing
(a locked KWallet stays locked until your first request). For each request `ClientRun` starts
`freefall-linux app` (`../README.md`, "For desktop apps"), which asks for
consent, opens the screen and sends back the steps. `Recorder` holds a push to
talk recording in memory and `ClientRun` passes it on; the brain transcribes it. The QML in `src/qml` shows
them. `FREEFALL_BRAIN` and `FREEFALL_CLIENT` point the app at another brain or
client.

Tests, without a desktop, a network or a key: `make kde && make test-kde`.
