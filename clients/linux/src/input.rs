//! Planned events to Linux input operations, and the background-mode rule.
//!
//! Background mode never touches the pointer or the keyboard: on Linux it
//! acts only through AT-SPI on the bound target's elements (`press #N`,
//! `type #N`, `focus #N`), so coordinate input is refused there. Drive mode
//! posts system input through XTest (X11) or the RemoteDesktop portal
//! (Wayland); both use the operations below.

use freefall_client_core::backend::Input;
use freefall_client_core::lines::Button;
use freefall_client_core::plan::{Held, PlannedEvent};
use freefall_client_core::privacy::TargetBinding;
use freefall_client_core::protocol::Mode;

use crate::keysyms;

#[derive(Debug, Clone, PartialEq)]
pub enum Op {
    /// Absolute pointer position in global points (X11 root pixels).
    Motion {
        x: f64,
        y: f64,
    },
    Button {
        button: Button,
        press: bool,
    },
    /// X button 4 to 7, `count` clicks.
    Scroll {
        x_button: u8,
        count: u32,
    },
    Key {
        keysym: u32,
        press: bool,
    },
    Sleep {
        ms: u64,
    },
}

pub fn ops(events: &[PlannedEvent]) -> Result<Vec<Op>, String> {
    let mut out = Vec::new();
    for e in events {
        match e {
            PlannedEvent::MouseMove { x, y } => out.push(Op::Motion { x: *x, y: *y }),
            PlannedEvent::MouseDown { button } => out.push(Op::Button {
                button: *button,
                press: true,
            }),
            PlannedEvent::MouseUp { button } => out.push(Op::Button {
                button: *button,
                press: false,
            }),
            PlannedEvent::Scroll { dx, dy } => {
                for (b, n) in keysyms::scroll_buttons(*dx, *dy) {
                    out.push(Op::Scroll { x_button: b, count: n });
                }
            }
            PlannedEvent::KeyDown { key } => out.push(Op::Key {
                keysym: keysyms::keysym(key)?,
                press: true,
            }),
            PlannedEvent::KeyUp { key } => out.push(Op::Key {
                keysym: keysyms::keysym(key)?,
                press: false,
            }),
            PlannedEvent::Unicode { text } => {
                for c in text.chars() {
                    let keysym = keysyms::char_keysym(c).ok_or("bad_command: control character in text")?;
                    out.push(Op::Key { keysym, press: true });
                    out.push(Op::Key { keysym, press: false });
                }
            }
            PlannedEvent::Sleep { ms } => out.push(Op::Sleep { ms: *ms }),
        }
    }
    Ok(out)
}

pub const BACKGROUND_REFUSAL: &str = "bad_command: background mode on Linux acts on elements only (press #N, type #N, focus #N); pointer and keys need drive mode";

/// Where drive input goes: XTest or the RemoteDesktop portal.
pub trait Poster {
    fn name(&self) -> &'static str;
    /// May the events go out now? `held`: what the agent itself holds down.
    fn ready(&self, _held: &Held) -> Result<(), String> {
        Ok(())
    }
    fn post_op(&mut self, op: &Op) -> Result<(), String>;
    /// After a batch of operations.
    fn flush(&mut self) -> Result<(), String> {
        Ok(())
    }
}

/// Drive input over a [`Poster`] that knows what it holds down, so a stop,
/// a failed post or the end of the run never leaves a key or button pressed.
pub struct Tracked<P> {
    poster: P,
    held: Held,
}

impl<P: Poster> Tracked<P> {
    pub fn new(poster: P) -> Self {
        Tracked {
            poster,
            held: Held::default(),
        }
    }

    fn send(&mut self, events: &[PlannedEvent]) -> Result<(), String> {
        for event in events {
            // Counted before it goes out: a press that failed half way may
            // still be down, and letting go of a key that is up is harmless.
            if matches!(event, PlannedEvent::KeyDown { .. } | PlannedEvent::MouseDown { .. }) {
                self.held.apply(event);
            }
            for op in ops(std::slice::from_ref(event))? {
                self.poster.post_op(&op)?;
            }
            self.held.apply(event);
        }
        self.poster.flush()
    }

    fn release(&mut self, events: Vec<PlannedEvent>) -> Result<Vec<String>, String> {
        let names = self.held.names();
        // Each on its own: one that fails must not keep the others down.
        let failed = events
            .iter()
            .filter_map(|e| self.send(std::slice::from_ref(e)).err())
            .last();
        match failed {
            Some(err) => Err(err),
            None => {
                self.held.clear();
                Ok(names)
            }
        }
    }
}

impl<P: Poster> Input for Tracked<P> {
    fn name(&self) -> &'static str {
        self.poster.name()
    }
    fn post(
        &mut self,
        events: &[PlannedEvent],
        mode: Mode,
        target: Option<TargetBinding>,
    ) -> Result<&'static str, String> {
        if mode != Mode::Drive {
            return ElementsOnly.post(events, mode, target);
        }
        self.poster.ready(&self.held)?;
        ops(events)?; // a bad event stops the line before any of it goes out
        self.send(events)?;
        Ok("hid-events")
    }
    fn held(&self) -> Vec<String> {
        self.held.names()
    }
    fn release_all(&mut self) -> Result<Vec<String>, String> {
        self.release(self.held.release_events())
    }
    fn let_go(&mut self) -> Result<Vec<String>, String> {
        self.release(self.held.let_go_events())
    }
}

/// Background and dry-run input: posts nothing. Drive mode gets a real backend.
pub struct ElementsOnly;

impl Input for ElementsOnly {
    fn name(&self) -> &'static str {
        "at-spi"
    }
    fn post(
        &mut self,
        _events: &[PlannedEvent],
        mode: Mode,
        _target: Option<TargetBinding>,
    ) -> Result<&'static str, String> {
        match mode {
            Mode::Background => Err(BACKGROUND_REFUSAL.into()),
            Mode::Drive => Err("bad_command: drive mode was not set up for this session".into()),
            Mode::DryRun | Mode::Guide => Err("bad_command: this mode posts nothing".into()),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn scroll_commands_keep_the_page_direction() {
        // Public #322: `scroll X Y DX DY` is in screenshot pixels, DY > 0
        // down. 120 px (the brain's NOTCH_PX) are one click.
        use freefall_client_core::lines::parse;
        use freefall_client_core::plan::{Mapping, plan};

        let map = Mapping {
            region: [0.0, 0.0, 128.0, 96.0],
            frame: [128, 96],
        };
        let scroll = |s: &str| ops(&plan(&parse(s).unwrap(), &map).unwrap()).unwrap();
        assert_eq!(
            scroll("scroll 64 48 0 360")[1..],
            [Op::Scroll { x_button: 5, count: 3 }]
        );
        assert_eq!(
            scroll("scroll 64 48 80 -120")[1..],
            [
                Op::Scroll { x_button: 4, count: 1 },
                Op::Scroll { x_button: 7, count: 1 },
            ]
        );
        assert_eq!(scroll("scroll 64 48 0 3")[1..], [Op::Scroll { x_button: 5, count: 1 }]);
        assert_eq!(
            scroll("scroll 64 48 -80000 0")[1..],
            [Op::Scroll {
                x_button: 6,
                count: 100
            }]
        );
    }

    #[test]
    fn events_to_ops() {
        let ev = vec![
            PlannedEvent::MouseMove { x: 10.5, y: 20.5 },
            PlannedEvent::MouseDown { button: Button::Left },
            PlannedEvent::MouseUp { button: Button::Left },
            PlannedEvent::Scroll { dx: 0, dy: -6 },
            PlannedEvent::KeyDown { key: "ctrl".into() },
            PlannedEvent::KeyUp { key: "ctrl".into() },
            PlannedEvent::Unicode { text: "é\n".into() },
            PlannedEvent::Sleep { ms: 5 },
        ];
        let o = ops(&ev).unwrap();
        assert_eq!(o[0], Op::Motion { x: 10.5, y: 20.5 });
        assert_eq!(o[3], Op::Scroll { x_button: 5, count: 2 });
        assert_eq!(
            o[4],
            Op::Key {
                keysym: 0xffe3,
                press: true
            }
        );
        assert_eq!(
            &o[6..10],
            &[
                Op::Key {
                    keysym: 0xe9,
                    press: true
                },
                Op::Key {
                    keysym: 0xe9,
                    press: false
                },
                Op::Key {
                    keysym: 0xff0d,
                    press: true
                },
                Op::Key {
                    keysym: 0xff0d,
                    press: false
                },
            ]
        );
        assert!(ops(&[PlannedEvent::KeyDown { key: "hyper".into() }]).is_err());
        assert!(ops(&[PlannedEvent::Unicode { text: "\u{7}".into() }]).is_err());
    }

    /// Records what goes out, and fails on operation number `fail_at`.
    #[derive(Default)]
    struct Recorder {
        ops: Vec<Op>,
        fail_at: Option<usize>,
    }

    impl Poster for Recorder {
        fn name(&self) -> &'static str {
            "recorder"
        }
        fn post_op(&mut self, op: &Op) -> Result<(), String> {
            if self.fail_at == Some(self.ops.len()) {
                self.fail_at = None;
                return Err("gone".into());
            }
            self.ops.push(op.clone());
            Ok(())
        }
    }

    #[test]
    fn a_held_key_and_a_half_posted_click_are_let_go() {
        let shift = keysyms::keysym("shift").unwrap();
        let mut t = Tracked::new(Recorder::default());
        t.post(&[PlannedEvent::KeyDown { key: "shift".into() }], Mode::Drive, None)
            .unwrap();
        assert_eq!(t.held(), ["shift"]);
        assert_eq!(t.let_go().unwrap(), ["shift"]);
        assert_eq!(
            t.poster.ops.last(),
            Some(&Op::Key {
                keysym: shift,
                press: false
            })
        );
        assert!(t.held().is_empty());

        // The button went down and the connection failed on the way up.
        let click = [
            PlannedEvent::MouseMove { x: 5.0, y: 6.0 },
            PlannedEvent::MouseDown { button: Button::Left },
            PlannedEvent::MouseUp { button: Button::Left },
        ];
        t.poster.fail_at = Some(t.poster.ops.len() + 2);
        assert!(t.post(&click, Mode::Drive, None).is_err());
        assert_eq!(t.held(), ["mouse_left"]);
        assert_eq!(t.let_go().unwrap(), ["mouse_left"]);
        assert_eq!(
            t.poster.ops.last(),
            Some(&Op::Button {
                button: Button::Left,
                press: false
            })
        );
        assert!(t.post(&click, Mode::Background, None).is_err());
    }

    #[test]
    fn background_never_posts_coordinates() {
        let mut i = ElementsOnly;
        let r = i.post(&[PlannedEvent::MouseMove { x: 1.0, y: 1.0 }], Mode::Background, None);
        assert_eq!(r, Err(BACKGROUND_REFUSAL.into()));
        assert!(i.post(&[], Mode::Guide, None).is_err());
    }
}
