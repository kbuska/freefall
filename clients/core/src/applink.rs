//! A client a desktop app drives over its stdin and stdout, one JSON object
//! per line. It is toolkit-neutral on purpose: the KDE app (`clients/kde`)
//! uses it, and a GTK, Tauri or terminal shell can use the same thing. The
//! app draws; everything that decides what is captured, sent or posted stays
//! here and in the session.
//!
//! One process serves one request, so the screen is shared only while a
//! request runs. The request comes on stdin, not in the arguments: other
//! users on the computer can read a process's command line.
//!
//! App to client:
//!
//! ```text
//! {"type":"request","text":"open the downloads folder"}
//! {"type":"request","audio":"<base64 of PCM16, mono, 24 kHz>"}
//! {"type":"prepare","early":false}
//! {"type":"sound","audio":"<the next part of the recording, same format>"}
//! {"type":"consent","accept":true}
//! {"type":"confirm","id":"...","approve":true,"allow_typing":false}
//! {"type":"stop"}
//! ```
//!
//! Client to app (`event` names the kind, the full list is in
//! `clients/README.md`): `hello`, `session`, `state`, `hearing`, `heard`,
//! `step`, `confirm`, `say`, `note`, `error`, `draw`, `summary`,
//! `ended`. `ended` is always the last line.
//!
//! `prepare` may come first, when the user starts to talk: the client asks for
//! consent and opens the screen, says `ready`, and sends nothing of it before
//! the `request` follows. `sound` then passes the recording on while the user
//! still talks, and the `request` carries only the rest of it. With `early`,
//! pictures of the screen go to the brain meanwhile too, so it can ask the
//! model in a pause. Nothing is clicked, typed or opened before the `request`:
//! the brain has no task until then.
//!
//! `--mode drive` clicks and types for real. An app passes it only while the
//! user has turned that on, and shows its Stop button or shortcut meanwhile.
//! Each `confirm` is a question for the user; no answer is a no.
//!
//! Nothing on the screen is opened (on Wayland, not even the screen-share
//! dialog) before the user accepted the recipients. The end of stdin is a
//! stop: a client never outlives the app that shows its Stop button.
//!
//! `step` lines carry the command as written, typed text included, because
//! the user is there to check it. An app shows them and must not log them.

use std::cell::{Cell, RefCell};
use std::collections::{HashMap, VecDeque};
use std::io::BufRead;
use std::path::PathBuf;
use std::rc::Rc;
use std::sync::mpsc::{Receiver, Sender, TryRecvError};
use std::time::{Duration, Instant};

use data_encoding::BASE64;
use serde::Deserialize;
use serde_json::{Value, json};

use crate::backend::Backends;
use crate::consent::Gate;
use crate::disclosure;
use crate::fakes;
use crate::lines;
use crate::owner;
use crate::privacy;
use crate::privacy::{CaptureScope, TargetBinding};
use crate::protocol::{BrainEvent, LiveTranscript, Mode, SessionCreated};
use crate::runner::{Args, REFUSED_REQUEST};
use crate::safety::{ConfirmPolicy, UserEvent, UserEventKind};
use crate::session::{Client, ClientConfig, Opener, Picture, UserMonitor, plain_typing};
use crate::transport::{Transport, WsTransport};

/// The version of this line protocol, in `hello`.
pub const VERSION: u32 = 2;

/// One line to the app.
pub type Event = Value;

const CONNECT: Duration = Duration::from_secs(5);
const FRAME_EVERY: Duration = Duration::from_secs(1);
/// While acting, the brain waits for a frame that shows what the last line did.
const FRAME_EVERY_ACTING: Duration = Duration::from_millis(400);

/// What the app sends.
#[derive(Debug, Clone, PartialEq, Deserialize)]
#[serde(tag = "type", rename_all = "snake_case")]
pub enum Control {
    /// What the user typed, or the push to talk recording of what they said:
    /// one of the two.
    Request {
        #[serde(default)]
        text: String,
        #[serde(default)]
        audio: String,
        /// Earlier requests and how they went, so "close it" means something.
        /// Each run is a new session, and the brain keeps nothing between two.
        #[serde(default)]
        earlier: String,
    },
    /// A request follows: get ready for it. `early`: let the brain see the
    /// screen while the user talks.
    Prepare {
        #[serde(default)]
        early: bool,
        /// As in the request, for what the brain asks the model before it.
        #[serde(default)]
        earlier: String,
    },
    /// After `prepare`: the next part of the recording.
    Sound {
        audio: String,
    },
    Consent {
        accept: bool,
    },
    /// The answer to a `confirm` event. `allow_typing`: for the rest of this
    /// request, type plain text without asking although nothing can tell
    /// whether the field is a password field.
    Confirm {
        id: String,
        approve: bool,
        #[serde(default)]
        allow_typing: bool,
    },
    Stop,
}

/// How a run ended, as `outcome` in `ended`.
#[derive(Debug, Clone, PartialEq)]
pub enum Outcome {
    Done,
    Stopped,
    /// The user did not accept the recipients: no screen was opened.
    Declined,
    TimedOut,
    Failed(String),
}

impl Outcome {
    fn name(&self) -> &'static str {
        match self {
            Outcome::Done => "done",
            Outcome::Stopped => "stopped",
            Outcome::Declined => "declined",
            Outcome::TimedOut => "timed_out",
            Outcome::Failed(_) => "failed",
        }
    }

    pub fn exit_code(&self) -> i32 {
        i32::from(matches!(self, Outcome::TimedOut | Outcome::Failed(_)))
    }
}

/// The screen, once the user said yes: what [`serve`] opens for the run.
pub struct Opened {
    pub backends: Backends,
    /// The app instance `--private` binds to.
    pub target: TargetBinding,
    /// Stops the desktop provides next to the app's own Stop.
    pub user_events: UserMonitor,
    /// Opens apps, folders and links in drive mode.
    pub opener: Option<Opener>,
}

/// Read controls from `input` into `tx` until it ends. The end, or a line
/// that is not a control, is a stop: what the app meant is not known.
pub fn read_controls(input: impl BufRead, tx: Sender<Control>) {
    for line in input.lines() {
        let Ok(line) = line else { break };
        if line.trim().is_empty() {
            continue;
        }
        let control = serde_json::from_str(&line).unwrap_or(Control::Stop);
        if tx.send(control).is_err() {
            return;
        }
    }
    let _ = tx.send(Control::Stop);
}

/// What the user asked for.
enum Request {
    Text(String),
    /// PCM16, mono, 24 kHz.
    Audio(Vec<u8>),
}

fn samples(audio: &str) -> Result<Vec<u8>, String> {
    match BASE64.decode(audio.as_bytes()) {
        Ok(pcm) if pcm.len() % 2 == 0 => Ok(pcm),
        _ => Err("the recording is not base64 of 16-bit samples".into()),
    }
}

impl Request {
    /// `sounded`: part of the recording went ahead, so the rest may be empty.
    fn new(text: String, audio: &str, sounded: bool) -> Result<Request, String> {
        match (text.trim().is_empty(), audio.is_empty() && !sounded) {
            (false, true) => Ok(Request::Text(text)),
            (true, false) => samples(audio).map(Request::Audio),
            _ => Err("the first line must be a request with text or audio".into()),
        }
    }
}

/// The app's side of the pipe, shared by the consent question and the
/// session's user monitor.
struct Inbox {
    rx: Receiver<Control>,
    stopped: Cell<bool>,
    /// The last answer to a confirmation: id, approve, allow_typing.
    answer: RefCell<Option<(String, bool, bool)>>,
    /// The request that came after `prepare`: text, audio, earlier.
    request: RefCell<Option<(String, String, String)>>,
    /// Parts of the recording that did not go to the brain yet.
    sound: RefCell<VecDeque<String>>,
}

impl Inbox {
    /// The next control; a stop, or an app that is gone, is `Stop` from then on.
    fn wait(&self) -> Control {
        if self.stopped.get() {
            return Control::Stop;
        }
        let c = self.rx.recv().unwrap_or(Control::Stop);
        self.stopped.set(c == Control::Stop);
        c
    }

    /// The answer to the consent question. A prepared request can come before
    /// it: the user let go of the talk key and then answers.
    fn wait_consent(&self) -> bool {
        loop {
            match self.wait() {
                Control::Consent { accept } => return accept,
                Control::Request { text, audio, earlier } => self.keep(text, audio, earlier),
                Control::Sound { audio } => self.sound.borrow_mut().push_back(audio),
                _ => return false,
            }
        }
    }

    fn keep(&self, text: String, audio: String, earlier: String) {
        self.request.borrow_mut().get_or_insert((text, audio, earlier));
    }

    /// Whether the app asked to stop, without waiting.
    fn poll(&self) -> bool {
        while !self.stopped.get() {
            match self.rx.try_recv() {
                Ok(Control::Stop) | Err(TryRecvError::Disconnected) => self.stopped.set(true),
                Ok(Control::Confirm {
                    id,
                    approve,
                    allow_typing,
                }) => *self.answer.borrow_mut() = Some((id, approve, allow_typing)),
                Ok(Control::Request { text, audio, earlier }) => self.keep(text, audio, earlier),
                Ok(Control::Sound { audio }) => self.sound.borrow_mut().push_back(audio),
                Ok(_) => {} // a late answer
                Err(TryRecvError::Empty) => break,
            }
        }
        self.stopped.get()
    }
}

type Out = Rc<RefCell<dyn FnMut(Value)>>;

fn emit(out: &Out, v: Value) {
    (out.borrow_mut())(v);
}

/// Serve one request. `open` builds the screen backends and runs only after
/// the yes; `consent_file` keeps the accepted recipients (None for `--fake`
/// runs, which send the fixture frame and do not ask).
pub fn serve(
    client_name: &str,
    a: &Args,
    rx: Receiver<Control>,
    out: impl FnMut(Value) + 'static,
    consent_file: Option<PathBuf>,
    open: impl FnOnce() -> Result<Opened, String>,
) -> Outcome {
    let out: Out = Rc::new(RefCell::new(out));
    let inbox = Rc::new(Inbox {
        rx,
        stopped: Cell::new(false),
        answer: RefCell::default(),
        request: RefCell::default(),
        sound: RefCell::default(),
    });
    emit(
        &out,
        json!({"event": "hello", "version": VERSION, "client": client_name, "mode": a.mode.as_str()}),
    );
    let outcome = run(client_name, a, &inbox, &out, consent_file, open).unwrap_or_else(Outcome::Failed);
    let message = match &outcome {
        Outcome::Failed(why) => why.as_str(),
        _ => "",
    };
    emit(
        &out,
        json!({"event": "ended", "outcome": outcome.name(), "message": message}),
    );
    outcome
}

fn run(
    client_name: &str,
    a: &Args,
    inbox: &Rc<Inbox>,
    out: &Out,
    consent_file: Option<PathBuf>,
    open: impl FnOnce() -> Result<Opened, String>,
) -> Result<Outcome, String> {
    let mut early = false;
    let mut known = String::new(); // the earlier requests the brain has
    let request = match inbox.wait() {
        Control::Request { text, audio, earlier } => Some((Request::new(text, &audio, false)?, earlier)),
        Control::Prepare { early: e, earlier } => {
            early = e;
            known = earlier;
            None
        }
        Control::Stop => return Ok(Outcome::Stopped),
        _ => return Err("the first line must be a request".into()),
    };
    let mut gate = (!a.fake).then(|| consent_gate(consent_file, a.yes, inbox.clone(), out.clone()));

    // First without a screen: the fake backends only fill in the session, and
    // no frame is sent. The brain says who receives what, and the user answers.
    let ask_only = Args {
        mode: Mode::DryRun,
        ..a.clone()
    };
    let (probe, created) = connect(
        client_name,
        &ask_only,
        fakes::backends(None).0,
        fakes_scope(),
        false,
        false,
    )?;
    let recipients = recipients(a, &created);
    emit(
        out,
        json!({
            "event": "session",
            "brain": created.brain,
            "provider": created.provider,
            "verified": probe.cfg.owner_token.is_some(),
            "recipients": recipients,
        }),
    );
    if let Some(gate) = &mut gate
        && let Some(end) = ask(gate, &recipients, inbox)?
    {
        return Ok(end);
    }
    drop(probe);
    if inbox.poll() {
        return Ok(Outcome::Stopped);
    }

    emit(out, json!({"event": "state", "state": "opening_screen"}));
    let opened = open()?;
    let scope = match &a.private {
        Some(name) => CaptureScope::Private {
            display: 1,
            binding: opened.target,
            name: name.clone(),
        },
        None => fakes_scope(),
    };
    let (mut c, created) = connect(client_name, a, opened.backends, scope, opened.opener.is_some(), a.draw)?;
    // The same question for the session that gets the frames: answered already
    // unless the brain changed its recipients in between.
    if let Some(gate) = &mut gate
        && let Some(end) = ask(gate, &self::recipients(a, &created), inbox)?
    {
        return Ok(end);
    }
    if a.screens.at.is_some()
        && let Some(origin) = c.display_origin()
    {
        // The user may not share the one the app asked for.
        emit(out, json!({"event": "screen", "origin": origin}));
    }
    c.set_user_monitor(user_monitor(inbox.clone(), opened.user_events));
    if let Some(opener) = opened.opener {
        c.set_opener(opener);
    }
    if a.draw {
        let out = out.clone();
        c.set_drawer(Box::new(move |mut drawing| {
            if drawing["shape"] == "answer" {
                emit(&out, json!({"event": "say", "text": drawing["text"]}));
            } else {
                drawing["event"] = json!("draw");
                emit(&out, drawing);
            }
        }));
    }
    let (request, earlier) = match request {
        Some(request) => request,
        None => {
            if !known.trim().is_empty() {
                c.send_memory(&known)?;
            }
            emit(out, json!({"event": "state", "state": "ready"}));
            match wait_for_request(&mut c, inbox, out, early)? {
                Some(request) => request,
                None => return Ok(Outcome::Stopped),
            }
        }
    };
    if !earlier.trim().is_empty() && earlier != known {
        c.send_memory(&earlier)?;
    }
    let outcome = work(&mut c, a, &request, inbox, out);
    c.release_input();
    outcome
}

/// The request a `prepare` announced, or None when the user stops instead. The
/// session is kept alive meanwhile, and the recording goes to the brain as it
/// comes. A frame goes too only with `early`, once there is sound.
fn wait_for_request(
    c: &mut Client<WsTransport>,
    inbox: &Inbox,
    out: &Out,
    early: bool,
) -> Result<Option<(Request, String)>, String> {
    let mut sounded = false;
    let mut last_frame: Option<Instant> = None;
    loop {
        c.poll_user()?;
        if c.stopped() {
            return Ok(None);
        }
        for audio in inbox.sound.take() {
            c.send_audio(&samples(&audio)?)?;
            sounded = true;
        }
        if let Some((text, audio, earlier)) = inbox.request.take() {
            return Request::new(text, &audio, sounded).map(|request| Some((request, earlier)));
        }
        if early && sounded && last_frame.is_none_or(|t| t.elapsed() >= FRAME_EVERY) {
            c.capture_once()?;
            last_frame = Some(Instant::now());
        }
        if let Some(BrainEvent::Transcript(words)) = c.pump(Duration::from_millis(20))? {
            hearing(&words, out);
        }
    }
}

/// The words so far, while the user talks or right after.
fn hearing(words: &LiveTranscript, out: &Out) {
    if words.role == "user" && !words.text.is_empty() {
        emit(out, json!({"event": "hearing", "text": words.text}));
    }
}

fn fakes_scope() -> CaptureScope {
    CaptureScope::FullScreen { display: 1 }
}

fn connect(
    client_name: &str,
    a: &Args,
    backends: Backends,
    scope: CaptureScope,
    can_open: bool,
    can_draw: bool,
) -> Result<(Client<WsTransport>, SessionCreated), String> {
    let mut cfg = ClientConfig::new(client_name);
    cfg.owner_token = owner::from_env(&a.brain);
    cfg.mode = a.mode;
    // The app asked for drive because its user turned it on.
    cfg.drive_consent = a.mode == Mode::Drive;
    cfg.confirm = ConfirmPolicy::Ask;
    cfg.scope = scope;
    cfg.can_open = can_open;
    cfg.can_draw = can_draw;
    cfg.hide_password_managers = !a.show_password_managers;
    let mut c = Client::new(cfg, WsTransport::connect(&a.brain, CONNECT)?, backends);
    let created = c.start(CONNECT)?;
    Ok((c, created))
}

fn recipients(a: &Args, created: &SessionCreated) -> Vec<String> {
    let mut r = disclosure::recipients(created, &disclosure::env_base_url);
    r.extend(disclosure::brain_recipient(&a.brain));
    r
}

/// The terminal's consent gate with the app as the one who answers. The app
/// words the question itself, from `recipients`.
fn consent_gate(path: Option<PathBuf>, yes: bool, inbox: Rc<Inbox>, out: Out) -> Gate {
    let ask = move |_question: &str| {
        emit(&out, json!({"event": "state", "state": "waiting_for_consent"}));
        Some(if inbox.wait_consent() { "y" } else { "n" }.to_string())
    };
    Gate::new(path, yes, Box::new(ask))
}

/// None: accepted. Otherwise how the run ends.
fn ask(gate: &mut Gate, recipients: &[String], inbox: &Inbox) -> Result<Option<Outcome>, String> {
    match gate.check(recipients, &mut |_| {}) {
        Ok(()) => Ok(None),
        Err(_) if inbox.stopped.get() => Ok(Some(Outcome::Stopped)),
        Err(why) if why == crate::consent::DECLINED => Ok(Some(Outcome::Declined)),
        Err(why) => Err(why),
    }
}

/// The app's Stop reaches the session as Esc twice, next to the desktop's own.
fn user_monitor(inbox: Rc<Inbox>, mut desktop: UserMonitor) -> UserMonitor {
    let start = Instant::now();
    let mut told = false;
    Box::new(move || {
        let mut events = desktop();
        if inbox.poll() && !told {
            told = true;
            let esc = UserEvent {
                kind: UserEventKind::KeyDown { escape: true },
                tag: 0,
                t: start.elapsed().as_secs_f64(),
            };
            events.extend([esc, esc]);
        }
        events
    })
}

/// What was already told to the app, so each result, reply and note goes out once.
#[derive(Default)]
struct Told {
    results: usize,
    said: usize,
    log: usize,
    /// The commands that came in and have no result yet.
    lines: HashMap<String, String>,
    /// The last line was plain typing, held back because the field with the
    /// focus could not be read. The brain asks about it next.
    unread: bool,
}

impl Told {
    fn flush(&mut self, c: &Client<WsTransport>, out: &Out) {
        for r in &c.results[self.results..] {
            let line = self.lines.remove(&r.cmd_id).unwrap_or_default();
            // `say`, `done`, `wait` and notes plan no input: not a step to show.
            let parsed = lines::parse(&line);
            let acts = parsed.as_ref().is_ok_and(|l| l.posts_input());
            let held_back = r.error.as_deref() == Some(privacy::SECURE_FIELD);
            self.unread = held_back && parsed.is_ok_and(|l| plain_typing(&l));
            if held_back {
                continue; // not a failed step: a question follows
            }
            if acts || !r.ok {
                emit(
                    out,
                    json!({"event": "step", "id": r.cmd_id, "line": line, "ok": r.ok, "error": r.error}),
                );
            }
        }
        self.results = c.results.len();
        for text in &c.said[self.said..] {
            emit(out, json!({"event": "say", "text": text}));
        }
        self.said = c.said.len();
        let mut last = self.log.checked_sub(1).and_then(|i| c.log.get(i));
        for line in &c.log[self.log..] {
            // A hidden target logs the same refusal once per capture, and a
            // brain error has its own event.
            if last != Some(line) && !line.starts_with("brain error ") {
                emit(out, json!({"event": "note", "text": line}));
            }
            last = Some(line);
        }
        self.log = c.log.len();
    }
}

/// The brain asks about this line only because nothing names the focused
/// field, and the line is plain typing. Its risk check found nothing: a
/// risky line comes with another reason, or none.
fn asks_about_unread_typing(summary: &str) -> bool {
    summary
        .strip_suffix(" (the focused element is unknown)")
        .and_then(|line| lines::parse(line).ok())
        .is_some_and(|line| plain_typing(&line))
}

/// Pass the pending confirmation to the app and its answer to the brain.
/// Returns whether the user still has to answer.
fn confirm(
    c: &mut Client<WsTransport>,
    q: &mut Question,
    told: &Told,
    inbox: &Inbox,
    out: &Out,
) -> Result<bool, String> {
    let Some(r) = c.asking().cloned() else {
        q.close(out);
        return Ok(false);
    };
    let unread = asks_about_unread_typing(&r.summary);
    if unread && c.typing_allowed {
        c.answer_confirm(true)?;
        return Ok(false);
    }
    if unread && q.id.is_none() && c.focus_is_plain() {
        c.approve_read()?;
        return Ok(false);
    }
    if q.id.as_ref() != Some(&r.confirm_id) {
        q.id = Some(r.confirm_id.clone());
        q.until = Instant::now() + Duration::from_secs_f64(r.countdown_s.clamp(0.0, 600.0));
        emit(
            out,
            json!({
                "event": "confirm",
                "id": r.confirm_id,
                "summary": r.summary,
                "seconds": r.countdown_s,
                "typing": unread || told.unread,
            }),
        );
    }
    let answer = inbox.answer.take().filter(|(id, ..)| *id == r.confirm_id);
    let (approve, allow_typing) = match answer {
        Some((_, approve, allow)) => (approve, approve && allow),
        None if Instant::now() >= q.until => (false, false),
        None => return Ok(true),
    };
    if approve {
        // What the question covered or changed on the screen is gone by now:
        // the line must not run on a picture from before it.
        c.capture_once()?;
        c.typing_allowed |= allow_typing;
    }
    c.answer_confirm(approve)?;
    q.close(out);
    Ok(false)
}

/// The confirmation the app is showing.
struct Question {
    id: Option<String>,
    until: Instant,
}

impl Question {
    fn close(&mut self, out: &Out) {
        if self.id.take().is_some() {
            emit(out, json!({"event": "state", "state": "thinking"}));
        }
    }
}

/// After an action: the next frame should show what it did, soon, but not the
/// moment in between (a button still pressed, a menu half open). So the
/// screen is looked at often, and sent once it changed and came to rest.
struct Effect {
    since: Instant,
    looked: Instant,
    /// The screen as it was at the last look, and since when it is different.
    changed: Option<(Picture, Instant)>,
}

/// How often it looks, and how long a screen that never rests may move.
const LOOK_EVERY: Duration = Duration::from_millis(50);
const REST_WITHIN: Duration = Duration::from_millis(400);
/// A small change can be only the button that was clicked: what it does may
/// still come, so the first of these is given that long.
const SMALL_AFTER: Duration = Duration::from_millis(350);
/// Nothing changed for this long: back to a frame now and then.
const EFFECT_WITHIN: Duration = Duration::from_millis(1500);

impl Effect {
    fn new() -> Effect {
        let now = Instant::now();
        Effect {
            since: now,
            looked: now,
            changed: None,
        }
    }

    /// Look at the screen when it is time. True: a frame was sent.
    fn look<T: Transport>(&mut self, c: &mut Client<T>) -> Result<bool, String> {
        if self.looked.elapsed() < LOOK_EVERY {
            return Ok(false);
        }
        self.looked = Instant::now();
        let Some(now) = c.grab()? else { return Ok(false) };
        let (before, since) = match self.changed.take() {
            Some(changed) => changed,
            None if c.is_new(&now) => {
                self.changed = Some((now, Instant::now()));
                return Ok(false);
            }
            None => return Ok(false),
        };
        let rests = now.same_as(&before) && (c.is_much_new(&now) || self.since.elapsed() >= SMALL_AFTER);
        if rests || since.elapsed() >= REST_WITHIN {
            c.send_picture(now)?;
            return Ok(true);
        }
        self.changed = Some((now, since));
        Ok(false)
    }

    fn over(&self) -> bool {
        self.changed.is_none() && self.since.elapsed() >= EFFECT_WITHIN
    }
}

fn work(c: &mut Client<WsTransport>, a: &Args, request: &Request, inbox: &Inbox, out: &Out) -> Result<Outcome, String> {
    let mut budget = Duration::from_secs(a.seconds);
    let start = Instant::now();
    let mut told = Told::default();
    let mut question = Question { id: None, until: start };
    let frame_every = if a.mode.posts_nothing() {
        FRAME_EVERY
    } else {
        FRAME_EVERY_ACTING
    };
    emit(out, json!({"event": "state", "state": "looking"}));
    c.capture_once()?;
    // A recording is no request until the brain says what it heard.
    let mut transcribing = matches!(request, Request::Audio(_));
    let mut live = false;
    match request {
        Request::Text(text) => {
            c.send_text(text)?;
            emit(out, json!({"event": "state", "state": "thinking"}));
        }
        Request::Audio(pcm) => {
            c.send_audio(pcm)?;
            c.end_audio()?;
            emit(out, json!({"event": "state", "state": "transcribing"}));
        }
    }
    let mut last_frame = Instant::now();
    let mut effect: Option<Effect> = None;
    let outcome = loop {
        let left = budget.saturating_sub(start.elapsed());
        if left.is_zero() {
            break Outcome::TimedOut;
        }
        c.poll_user()?;
        if c.stopped() {
            break Outcome::Stopped;
        }
        let turn = Instant::now();
        let done = c.results.len();
        let patience = if effect.is_some() {
            LOOK_EVERY
        } else {
            Duration::from_millis(100)
        };
        let event = c.pump(left.min(patience))?;
        if !a.mode.posts_nothing() && c.results[done..].iter().any(|r| r.ok) {
            effect = Some(Effect::new());
        }
        if let Some(BrainEvent::Commands(batch)) = &event {
            let new = batch.cmds.iter().map(|w| (w.cmd_id.clone(), w.line.clone()));
            told.lines.extend(new);
        }
        told.flush(c, out);
        if c.stopped() {
            break Outcome::Stopped;
        }
        if transcribing {
            match &event {
                Some(BrainEvent::TaskUpdated(t)) => {
                    transcribing = false;
                    emit(out, json!({"event": "heard", "text": t.title, "live": live}));
                    emit(out, json!({"event": "state", "state": "thinking"}));
                }
                Some(BrainEvent::Transcript(words)) => {
                    live |= words.is_final && words.role == "user";
                    hearing(words, out);
                }
                // The user said a stop word: the brain stopped and has no task.
                Some(BrainEvent::Label(l)) if l.label == "Paused" => break Outcome::Stopped,
                // Nothing was heard, or nothing could transcribe it.
                Some(BrainEvent::Error(e)) => break Outcome::Failed(e.message.clone()),
                _ => {}
            }
        }
        match event {
            Some(BrainEvent::TaskUpdated(t)) if t.state == "done" => {
                if let Some(text) = summary(&t.notes) {
                    emit(out, json!({"event": "summary", "text": text}));
                }
                break Outcome::Done;
            }
            Some(BrainEvent::TaskUpdated(t)) if t.state == "stopped" => {
                break Outcome::Failed("Freefall stopped the task before it was done".into());
            }
            Some(BrainEvent::Error(e)) => {
                emit(out, json!({"event": "error", "code": e.code, "message": e.message}));
                if REFUSED_REQUEST.contains(&e.code.as_str()) {
                    break Outcome::Failed(e.message);
                }
            }
            _ => {}
        }
        if confirm(c, &mut question, &told, inbox, out)? {
            // The app's question is on the screen: no frame shows it, and the
            // user's time is not the model's.
            budget += turn.elapsed();
            continue;
        }
        if let Some(e) = &mut effect {
            if e.look(c)? {
                last_frame = Instant::now();
                effect = None;
                continue;
            }
            if e.changed.is_some() {
                continue; // it is sent when it rests
            }
            if e.over() {
                effect = None;
            }
        }
        if last_frame.elapsed() >= frame_every {
            c.capture_once()?;
            last_frame = Instant::now();
        }
    };
    told.flush(c, out);
    Ok(outcome)
}

/// The model's own words for what it did, from a finished task's last note.
/// The brain's stand-ins for a model that gave none are not for the user.
fn summary(notes: &Value) -> Option<&str> {
    let text = notes.as_array()?.last()?.as_str()?.trim();
    let stand_in = matches!(text, "" | "done" | "asked") || text.starts_with("verified complete by step_done");
    (!stand_in).then_some(text)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::fakes;
    use crate::media::{self, MediaKind};
    use crate::protocol::{encode, ev};
    use crate::runner::{FAKE_TARGET, parse_args};
    use crate::transport::mem_pair;
    use std::sync::mpsc::channel;
    use std::thread::JoinHandle;
    use tungstenite::Message;

    /// What the stub brain got: frames per connection, confirmation answers,
    /// recorded audio, earlier requests.
    type Seen = (Vec<usize>, Vec<bool>, Vec<u8>, Vec<String>);

    /// A brain on a free loopback port. It answers each session with
    /// `created`, each request with `replies` and each confirmation with
    /// `done`. It returns how many frames each connection got, and the
    /// answers to its confirmations.
    fn brain(created: Value, replies: Vec<(&'static str, Value)>) -> (String, JoinHandle<Seen>) {
        let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let url = format!("ws://{}/v1/session", listener.local_addr().unwrap());
        let handle = std::thread::spawn(move || {
            let (mut frames, mut answers, mut audio, mut earlier) = (Vec::new(), Vec::new(), Vec::new(), Vec::new());
            let done = done().1;
            for stream in listener.incoming() {
                let stream = stream.unwrap();
                stream.set_read_timeout(Some(Duration::from_secs(10))).unwrap();
                let Ok(mut ws) = tungstenite::accept(stream) else {
                    break; // the plain connection `served` ends the stub with
                };
                frames.push(0);
                while let Ok(msg) = ws.read() {
                    let Message::Text(text) = msg else {
                        if let Message::Binary(b) = msg {
                            match media::decode(&b).unwrap() {
                                (MediaKind::AudioIn, .., pcm) => audio.extend_from_slice(pcm),
                                _ => *frames.last_mut().unwrap() += 1,
                            }
                        }
                        continue;
                    };
                    let v: Value = serde_json::from_str(&text).unwrap();
                    let send: Vec<(&str, &Value)> = match v["type"].as_str().unwrap() {
                        ev::SESSION_CREATE => vec![(ev::SESSION_CREATED, &created)],
                        ev::CONFIRM_REPLY => {
                            answers.push(v["data"]["approved"].as_bool().unwrap());
                            vec![(ev::TASK_UPDATED, &done)]
                        }
                        ev::MEMORY_SET => {
                            earlier.push(v["data"]["text"].as_str().unwrap().to_string());
                            Vec::new()
                        }
                        ev::INPUT_TEXT_APPEND | ev::INPUT_AUDIO_END => replies.iter().map(|(k, v)| (*k, v)).collect(),
                        _ => Vec::new(),
                    };
                    for (i, (kind, data)) in send.into_iter().enumerate() {
                        let text = encode(kind, Some("s_1"), 0.0, i as u64 + 1, data);
                        if ws.send(Message::text(text)).is_err() {
                            break;
                        }
                    }
                }
            }
            (frames, answers, audio, earlier)
        });
        (url, handle)
    }

    fn created() -> Value {
        json!({"session": "s_1", "brain": "freefall/0.3", "provider": "openrouter:anthropic/claude-haiku-5.5",
               "decider": "local", "stt": "off", "voice_local": false})
    }

    fn done() -> (&'static str, Value) {
        (ev::TASK_UPDATED, json!({"task_id": 1, "state": "done", "title": "t"}))
    }

    struct Served {
        outcome: Outcome,
        events: Vec<Value>,
        frames: Vec<usize>,
        answers: Vec<bool>,
        audio: Vec<u8>,
        earlier: Vec<String>,
        opened: bool,
    }

    impl Served {
        fn named(&self, event: &str) -> Vec<&Value> {
            self.events.iter().filter(|e| e["event"] == event).collect()
        }
    }

    /// Serve one run whose app sends `controls`, and stays (`stay`) or
    /// closes its end after them.
    fn served(replies: Vec<(&'static str, Value)>, controls: &[&str], file: Option<PathBuf>, stay: bool) -> Served {
        served_with(replies, controls, file, stay, None)
    }

    /// The user cancels half a second after the last of `controls`.
    fn served_then_stopped(controls: &[&str], file: Option<PathBuf>) -> Served {
        served_with(vec![], controls, file, true, Some(Duration::from_millis(500)))
    }

    fn served_with(
        replies: Vec<(&'static str, Value)>,
        controls: &[&str],
        file: Option<PathBuf>,
        stay: bool,
        stop: Option<Duration>,
    ) -> Served {
        let (url, stub) = brain(created(), replies);
        let args: Vec<String> = ["--brain", &url, "--seconds", "5"].map(String::from).to_vec();
        let mut a = parse_args(&args).unwrap();
        a.draw = true;
        let (tx, rx) = channel();
        let keep = stay.then(|| tx.clone());
        if stay {
            for line in controls {
                tx.send(serde_json::from_str(line).unwrap()).unwrap();
            }
        } else {
            read_controls(controls.join("\n").as_bytes(), tx.clone());
        }
        if let Some(after) = stop {
            let tx = tx.clone();
            std::thread::spawn(move || {
                std::thread::sleep(after);
                tx.send(Control::Stop)
            });
        }
        drop(tx);
        let events = Rc::new(RefCell::new(Vec::new()));
        let log = events.clone();
        let opened = Rc::new(Cell::new(false));
        let mark = opened.clone();
        let outcome = serve(
            "freefall-linux/0.3",
            &a,
            rx,
            move |v| log.borrow_mut().push(v),
            file,
            move || {
                mark.set(true);
                Ok(Opened {
                    backends: fakes::backends(None).0,
                    target: FAKE_TARGET,
                    user_events: Box::new(Vec::new),
                    opener: None,
                })
            },
        );
        drop(keep);
        // Not a WebSocket: ends the stub's accept loop.
        let addr = url.trim_start_matches("ws://").trim_end_matches("/v1/session");
        drop(std::net::TcpStream::connect(addr).unwrap());
        let events = events.borrow().clone();
        let (frames, answers, audio, earlier) = stub.join().unwrap();
        Served {
            outcome,
            events,
            frames,
            answers,
            audio,
            earlier,
            opened: opened.get(),
        }
    }

    fn consent_file(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("freefall-applink-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        dir.join(crate::consent::FILE)
    }

    const REQUEST: &str = r#"{"type":"request","text":"hi"}"#;
    const YES: &str = r#"{"type":"consent","accept":true}"#;
    const NO: &str = r#"{"type":"consent","accept":false}"#;
    const STOP: &str = r#"{"type":"stop"}"#;

    #[test]
    fn no_screen_is_opened_before_the_yes_and_the_yes_is_kept() {
        let file = consent_file("yes");
        let no = served(vec![done()], &[REQUEST, NO], Some(file.clone()), true);
        assert_eq!(no.outcome, Outcome::Declined);
        assert!(!no.opened, "no screen backend, so no screen-share dialog");
        assert_eq!(no.frames, [0]);
        assert_eq!(
            no.named("session")[0]["recipients"],
            json!(["OpenRouter (Anthropic model)"])
        );
        assert!(!file.exists());

        let yes = served(vec![done()], &[REQUEST, YES], Some(file.clone()), true);
        assert_eq!(yes.outcome, Outcome::Done);
        assert_eq!(yes.frames[0], 0, "the session that asked got no frame");
        assert!(yes.frames[1] >= 1);
        assert_eq!(yes.events.last().unwrap()["event"], "ended");

        // The next run does not ask.
        let again = served(vec![done()], &[REQUEST], Some(file.clone()), true);
        assert_eq!(again.outcome, Outcome::Done);
        assert!(again.events.iter().all(|e| e["state"] != "waiting_for_consent"));
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn steps_come_with_their_line_and_replies_come_once() {
        let file = consent_file("steps");
        let cmds = json!({"cmds": [
            {"cmd_id": "c_1", "line": "click 10 10", "frame_seq": 1},
            {"cmd_id": "c_2", "line": "say \"hello\""},
            {"cmd_id": "c_3", "line": "click 10 10", "frame_seq": 99},
        ]});
        let replies = vec![
            (ev::COMMANDS, cmds),
            (ev::SAY, json!({"text": "Hello."})),
            (ev::ERROR, json!({"code": "slow", "message": "still reading"})),
            done(),
        ];
        let s = served(replies, &[REQUEST, YES], Some(file.clone()), true);
        assert_eq!(s.outcome, Outcome::Done, "{:?}", s.events);
        let steps = s.named("step");
        assert_eq!(steps.len(), 2, "say is not a step: {steps:?}");
        assert_eq!(
            (&steps[0]["line"], &steps[0]["ok"]),
            (&json!("click 10 10"), &json!(true))
        );
        assert_eq!(steps[1]["error"], "no_frame_mapping");
        assert_eq!(s.named("say").len(), 1);
        assert_eq!(s.named("error")[0]["message"], "still reading");
        assert!(s.named("note").is_empty(), "the error is not repeated as a note");
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn a_recording_is_sent_after_the_yes_and_the_app_learns_what_was_heard() {
        let file = consent_file("audio");
        let pcm: Vec<u8> = (0..media::AUDIO_CHUNK_BYTES + 10).map(|i| i as u8).collect();
        let request = json!({"type": "request", "audio": BASE64.encode(&pcm)}).to_string();
        let no = served(vec![done()], &[&request, NO], Some(file.clone()), true);
        assert_eq!((no.outcome, no.audio.len()), (Outcome::Declined, 0));

        let active = json!({"task_id": 1, "state": "active", "title": "open the downloads folder"});
        let replies = vec![(ev::TASK_UPDATED, active), done()];
        let yes = served(replies, &[&request, YES], Some(file.clone()), true);
        assert_eq!(yes.outcome, Outcome::Done, "{:?}", yes.events);
        assert_eq!(yes.audio, pcm);
        let heard = yes.named("heard");
        assert_eq!(heard.len(), 1);
        assert_eq!(heard[0]["text"], "open the downloads folder");

        // Silence ends the run, and a spoken stop word is a stop.
        let e = json!({"code": "audio", "message": "No speech heard"});
        let silent = served(vec![(ev::ERROR, e)], &[&request], Some(file.clone()), true);
        assert_eq!(silent.outcome, Outcome::Failed("No speech heard".into()));
        let paused = (ev::LABEL_UPDATED, json!({"label": "Paused"}));
        let stop = served(vec![paused], &[&request], Some(file.clone()), true);
        assert_eq!(stop.outcome, Outcome::Stopped);
        for bad in [
            r#"{"type":"request"}"#,
            r#"{"type":"request","audio":"AA=="}"#,
            r#"{"type":"request","audio":"AAAA"}"#,
        ] {
            assert!(
                matches!(served(vec![], &[bad], None, true).outcome, Outcome::Failed(_)),
                "{bad}"
            );
        }
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn a_prepared_run_opens_the_screen_and_sends_nothing_before_the_request() {
        const PREPARE: &str = r#"{"type":"prepare"}"#;
        let file = consent_file("prepare");
        // The request may come before the answer about the recipients.
        let asked = served(vec![done()], &[PREPARE, REQUEST, YES], Some(file.clone()), true);
        assert_eq!(asked.outcome, Outcome::Done, "{:?}", asked.events);
        assert_eq!(asked.named("state").iter().filter(|e| e["state"] == "ready").count(), 1);
        let no = served(vec![done()], &[PREPARE, REQUEST, NO], None, true);
        assert_eq!((no.outcome, no.opened), (Outcome::Declined, false));

        let stopped = served(vec![done()], &[PREPARE], Some(file.clone()), false);
        assert_eq!(stopped.outcome, Outcome::Stopped);
        assert!(stopped.frames.iter().all(|n| *n == 0), "{:?}", stopped.frames);
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn the_recording_goes_ahead_while_the_user_talks_and_the_request_has_the_rest() {
        let file = consent_file("sound");
        let sound = |pcm: &[u8]| json!({"type": "sound", "audio": BASE64.encode(pcm)}).to_string();
        let rest = |pcm: &[u8]| json!({"type": "request", "audio": BASE64.encode(pcm)}).to_string();
        let words = |text: &str, end: bool| (ev::LIVE_TRANSCRIPT, json!({"role": "user", "text": text, "final": end}));
        let active = json!({"task_id": 1, "state": "active", "title": "open the settings"});
        let replies = || {
            vec![
                words("open the", false),
                words("open the settings", true),
                (ev::TASK_UPDATED, active.clone()),
                done(),
            ]
        };
        const PREPARE: &str = r#"{"type":"prepare","early":true}"#;
        // It may come before the answer about the recipients, and waits for it.
        let (one, two) = (sound(&[1, 0]), sound(&[2, 0]));
        let no = served(replies(), &[PREPARE, &one, NO], Some(file.clone()), true);
        assert_eq!((no.outcome, no.audio.len()), (Outcome::Declined, 0));
        let yes = served(
            replies(),
            &[PREPARE, &one, YES, &two, &rest(&[3, 0])],
            Some(file.clone()),
            true,
        );
        assert_eq!(yes.outcome, Outcome::Done, "{:?}", yes.events);
        assert_eq!(yes.audio, [1, 0, 2, 0, 3, 0]);
        assert_eq!(yes.named("hearing")[0]["text"], "open the");
        assert_eq!(yes.named("heard")[0]["live"], true);
        // All of it may have gone ahead. Without sound, that is no request.
        let all = served(replies(), &[PREPARE, &one, &rest(&[])], Some(file.clone()), true);
        assert_eq!((all.outcome, &all.audio[..]), (Outcome::Done, &[1, 0][..]));
        for bad in [
            &[PREPARE, &rest(&[])][..],
            &[PREPARE, r#"{"type":"sound","audio":"AA=="}"#],
        ] {
            let s = served(vec![], bad, Some(file.clone()), true);
            assert!(matches!(s.outcome, Outcome::Failed(_)), "{bad:?}");
        }
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn the_brain_sees_the_screen_early_only_when_the_app_says_so_and_the_user_talks() {
        let file = consent_file("early");
        let sound = json!({"type": "sound", "audio": BASE64.encode(&[1, 0])}).to_string();
        let _ = served(vec![done()], &[REQUEST, YES], Some(file.clone()), true); // the yes is kept
        let frames = |early: bool, talks: bool| {
            let prepare = json!({"type": "prepare", "early": early}).to_string();
            let mut controls = vec![prepare.as_str()];
            if talks {
                controls.push(&sound);
            }
            let s = served_then_stopped(&controls, Some(file.clone()));
            assert_eq!(s.outcome, Outcome::Stopped, "{:?}", s.events);
            s.frames[1]
        };
        assert_eq!(
            (frames(true, true), frames(true, false), frames(false, true)),
            (1, 0, 0)
        );
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn earlier_requests_go_along_only_when_the_app_sends_them() {
        let file = consent_file("earlier");
        let long = format!(
            r#"{{"type":"request","text":"close it","earlier":"{}"}}"#,
            "é".repeat(2100)
        );
        for prepare in [false, true] {
            let mut controls = vec![r#"{"type":"prepare"}"#, YES, &long];
            if !prepare {
                controls = vec![&long, YES];
            }
            let s = served(vec![done()], &controls, Some(file.clone()), true);
            assert_eq!(s.outcome, Outcome::Done, "{:?}", s.events);
            assert_eq!(s.earlier, vec!["é".repeat(2000)]);
        }
        // With `prepare`, the brain has them before the request, and once.
        let prepare = r#"{"type":"prepare","earlier":"opened it"}"#;
        let request = r#"{"type":"request","text":"close it","earlier":"opened it"}"#;
        let s = served(vec![done()], &[prepare, request], Some(file.clone()), true);
        assert_eq!(s.earlier, ["opened it"]);
        let s = served(vec![done()], &[REQUEST, YES], Some(file.clone()), true);
        assert!(s.earlier.is_empty());
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn drawings_and_the_written_answer_go_to_the_app() {
        let file = consent_file("draw");
        // The first real frame: `seq` 1 of the session that acts.
        let line = |id: &str, line: &str| json!({"cmd_id": id, "line": line, "frame_seq": 1});
        let cmds = json!({"mode": "dry-run", "cmds": [
            line("1", "box 10 20 30 40 \"Save\" @save color=red keep"),
            line("2", "arrow 1 1 999999 1"),
            line("3", "box #4"),
            line("4", "answer \"Press **Save**.\\nThen close it.\""),
            line("5", "clear"),
        ]});
        let s = served(
            vec![(ev::COMMANDS, cmds), done()],
            &[REQUEST, YES],
            Some(file.clone()),
            true,
        );
        let drawn = s.named("draw");
        assert_eq!(drawn.len(), 2, "{:?}", s.events);
        assert_eq!(
            (&drawn[0]["shape"], &drawn[0]["label"], &drawn[0]["w"]),
            (&json!("box"), &json!("Save"), &json!(30))
        );
        assert_eq!((&drawn[0]["id"], &drawn[0]["keep"]), (&json!("save"), &json!(true)));
        assert!(
            drawn[0]["frame"][0].is_u64() && drawn[0]["screen"][2].is_f64(),
            "{:?}",
            drawn[0]
        );
        assert_eq!(drawn[1]["shape"], "clear");
        assert_eq!(s.named("say")[0]["text"], "Press **Save**.\nThen close it.");
        assert_eq!(
            s.named("step").iter().filter(|e| e["ok"] == false).count(),
            2,
            "outside, and no table"
        );
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn a_finished_task_says_what_the_model_did() {
        let file = consent_file("summary");
        let end = json!({"task_id": 1, "state": "done", "title": "t", "notes": ["looked", "Opened the page."]});
        let s = served(vec![(ev::TASK_UPDATED, end)], &[REQUEST, YES], Some(file.clone()), true);
        assert_eq!(s.named("summary")[0]["text"], "Opened the page.");
        assert_eq!(summary(&json!(["verified complete by step_done (p=0.98)"])), None);
        assert_eq!(summary(&json!(["done"])), None);
        assert_eq!(summary(&Value::Null), None);
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn a_refused_request_ends_with_the_brains_words() {
        let file = consent_file("refused");
        let e = json!({"code": "missing_key", "message": "No key for OpenRouter."});
        let s = served(vec![(ev::ERROR, e)], &[REQUEST, YES], Some(file.clone()), true);
        assert_eq!(s.outcome, Outcome::Failed("No key for OpenRouter.".into()));
        assert_eq!(s.outcome.exit_code(), 1);
        assert_eq!(s.events.last().unwrap()["message"], "No key for OpenRouter.");
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn stop_and_an_app_that_goes_away_both_stop_the_run() {
        // Before anything, at the question, and while the brain works.
        let early = served(vec![], &[STOP], None, true);
        assert_eq!((early.outcome, early.frames.len()), (Outcome::Stopped, 0));
        let asked = served(vec![], &[REQUEST, STOP], Some(consent_file("stop")), true);
        assert_eq!((asked.outcome, asked.opened), (Outcome::Stopped, false));
        let file = consent_file("gone");
        let gone = served(vec![], &[REQUEST, YES], Some(file.clone()), false);
        assert_eq!(gone.outcome, Outcome::Stopped, "{:?}", gone.events);
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn a_confirmation_waits_for_the_user_and_silence_is_a_no() {
        let ask = |seconds: f64| {
            let q =
                json!({"confirm_id": "k1", "cmd_id": "c1", "summary": "press return (send)", "countdown_s": seconds});
            (ev::CONFIRM_REQUEST, q)
        };
        let file = consent_file("confirm");
        let run = |seconds: f64, answer: &[&str]| {
            let controls = [&[REQUEST, YES], answer].concat();
            served(vec![ask(seconds)], &controls, Some(file.clone()), true)
        };
        let yes = run(60.0, &[r#"{"type":"confirm","id":"k1","approve":true}"#]);
        assert_eq!((yes.outcome.clone(), &yes.answers[..]), (Outcome::Done, &[true][..]));
        let asked = yes.named("confirm")[0];
        assert_eq!(asked["summary"], "press return (send)");
        assert_eq!(asked["typing"], false);
        assert_eq!(yes.frames[1], 2, "a new picture goes out before the yes");

        let no = run(60.0, &[r#"{"type":"confirm","id":"k1","approve":false}"#]);
        assert_eq!(no.answers, [false]);
        let late = run(0.2, &[r#"{"type":"confirm","id":"other","approve":true}"#]);
        assert_eq!(late.answers, [false], "an answer to another question is none");
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    /// How long until the effect of an action was sent, when each look at the
    /// screen sees the next of `screens` (picture, tiles).
    fn effect_sent_after(screens: &[(u8, [u64; 100])]) -> Option<Duration> {
        let (client_end, mut brain) = mem_pair();
        let (backends, h) = fakes::backends(None);
        brain
            .send_text(encode(ev::SESSION_CREATED, Some("s_1"), 0.0, 1, &created()))
            .unwrap();
        let mut c = Client::new(ClientConfig::new("test"), client_end, backends);
        c.start(Duration::from_secs(1)).unwrap();
        *h.screens.borrow_mut() = screens.iter().map(|(p, t)| (vec![*p], t.to_vec())).collect();
        assert!(c.capture_once().unwrap());
        let mut effect = Effect::new();
        while !effect.over() {
            if effect.look(&mut c).unwrap() {
                return Some(effect.since.elapsed());
            }
            std::thread::sleep(Duration::from_millis(5));
        }
        None
    }

    #[test]
    fn what_an_action_did_is_sent_once_the_screen_rests() {
        let (old, new) = ([0; 100], [1; 100]);
        let mut button = old;
        button[0] = 1;
        assert_eq!(effect_sent_after(&[(0, old)]), None, "nothing changed");

        let window = effect_sent_after(&[(0, old), (0, old), (1, new), (2, new), (2, new)]).unwrap();
        assert!(window < SMALL_AFTER, "a new window is sent when it rests: {window:?}");

        let click = effect_sent_after(&[(0, old), (1, button)]).unwrap();
        assert!(click >= SMALL_AFTER, "a pressed button may not be all: {click:?}");

        let moving: Vec<_> = (0..60).map(|i| (i, [u64::from(i); 100])).collect();
        let moving = effect_sent_after(&moving).unwrap();
        assert!(moving >= REST_WITHIN && moving < EFFECT_WITHIN, "a video: {moving:?}");
    }

    #[test]
    fn typing_allowed_for_the_request_covers_plain_typing_only() {
        let ask = |id: &str, summary: &str| {
            let q = json!({"confirm_id": id, "cmd_id": "c1", "summary": summary, "countdown_s": 0.3});
            (ev::CONFIRM_REQUEST, q)
        };
        let unknown = "(the focused element is unknown)";
        let file = consent_file("typing");
        // The stub ends the task at the first answer, so each run asks once.
        let asked = |summary: &str| {
            let s = served(vec![ask("k1", summary)], &[REQUEST, YES], Some(file.clone()), true);
            s.named("confirm")[0]["typing"].as_bool().unwrap()
        };
        assert!(asked(&format!("type \"two words\" {unknown}")));
        assert!(!asked(&format!("press return {unknown}")));
        assert!(!asked(&format!("type \"a\\nb\" {unknown}")));
        assert!(!asked("type \"two words\""), "a risky line");
        let _ = std::fs::remove_dir_all(file.parent().unwrap());
    }

    #[test]
    fn a_stop_while_the_brain_works_reaches_the_session_as_esc_twice() {
        let (tx, rx) = channel();
        let inbox = Rc::new(Inbox {
            rx,
            stopped: Cell::new(false),
            answer: RefCell::default(),
            request: RefCell::default(),
            sound: RefCell::default(),
        });
        let mut monitor = user_monitor(inbox, Box::new(Vec::new));
        assert!(monitor().is_empty());
        tx.send(Control::Stop).unwrap();
        let mut arbiter = crate::safety::InputArbiter::new();
        let events = monitor();
        let last = events.into_iter().map(|e| arbiter.observe(e, false)).last();
        assert_eq!(last, Some(crate::safety::Decision::KillAll));
        assert!(monitor().is_empty(), "told once");
    }

    #[test]
    fn a_line_that_is_not_a_control_is_a_stop() {
        let (tx, rx) = channel();
        read_controls("\n{\"type\":\"dance\"}\n".as_bytes(), tx);
        assert_eq!(rx.iter().collect::<Vec<_>>(), [Control::Stop, Control::Stop]);
        let s = served(vec![], &[YES], None, true);
        assert!(matches!(s.outcome, Outcome::Failed(_)), "a request comes first");
    }
}
