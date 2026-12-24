//! `open "Name"` on Linux: find an installed app by name and start it.
//!
//! Apps come from the desktop entries of the XDG applications folders
//! (`<data dir>/applications/*.desktop`), the same list the desktop's own
//! launcher shows. A name matches, in this order and case-insensitively:
//! the entry's whole id (`org.kde.kcalc`), the last part of its id (`kcalc`),
//! the program in its `Exec` line, then its `Name`. The first level with
//! exactly one app wins; two apps at one level refuse (name the id), so a
//! name never picks an app by chance. Only plain applications that the
//! desktop would list are candidates: no files, folders, links or scripts.
//!
//! The app is started with `gio launch <file>` (or `gtk-launch <id>`), which
//! handles the Exec field codes; nothing goes through a shell.

use std::collections::HashSet;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use freefall_client_core::backend::Launcher;

/// One launchable desktop entry.
#[derive(Debug, Clone, PartialEq)]
pub struct Entry {
    /// File name without `.desktop` (`org.kde.kcalc`).
    pub id: String,
    pub name: String,
    /// Basename of the program in `Exec`, lower case (`kcalc`).
    pub program: String,
    pub path: PathBuf,
}

/// The `[Desktop Entry]` group of `text` as an [`Entry`], or None when it is
/// not a plain application the desktop would list.
pub fn parse(id: &str, path: &Path, text: &str) -> Option<Entry> {
    let (mut in_group, mut kind, mut name, mut exec) = (false, None, None, None);
    let (mut hidden, mut no_display) = (false, false);
    for line in text.lines() {
        let line = line.trim();
        if line.starts_with('[') {
            in_group = line == "[Desktop Entry]";
            continue;
        }
        let Some((key, value)) = line.split_once('=') else { continue };
        if !in_group {
            continue;
        }
        match key.trim() {
            "Type" => kind = Some(value.trim().to_string()),
            "Name" => name = Some(value.trim().to_string()),
            "Exec" => exec = Some(value.trim().to_string()),
            "Hidden" => hidden = value.trim() == "true",
            "NoDisplay" => no_display = value.trim() == "true",
            _ => {}
        }
    }
    if hidden || no_display || kind.as_deref() != Some("Application") {
        return None;
    }
    Some(Entry {
        id: id.to_string(),
        name: name.filter(|n| !n.is_empty())?,
        program: program(&exec?)?,
        path: path.to_path_buf(),
    })
}

/// The program of an `Exec` line: its first word, past `env VAR=value`
/// prefixes, as a lower-case basename.
fn program(exec: &str) -> Option<String> {
    let mut rest = exec.trim_start();
    let mut word = || -> Option<String> {
        rest = rest.trim_start();
        let (w, tail) = match rest.chars().next()? {
            q @ ('"' | '\'') => {
                let inner = &rest[1..];
                let end = inner.find(q).unwrap_or(inner.len());
                (&inner[..end], inner.get(end + 1..).unwrap_or(""))
            }
            _ => rest.split_at(rest.find(char::is_whitespace).unwrap_or(rest.len())),
        };
        rest = tail;
        Some(w.to_string())
    };
    let mut first = word()?;
    if Path::new(&first).file_name().is_some_and(|f| f == "env") {
        first = std::iter::from_fn(&mut word).find(|w| !w.contains('='))?;
    }
    let base = Path::new(&first).file_name()?.to_str()?.to_lowercase();
    (!base.is_empty() && !base.starts_with('%')).then_some(base)
}

/// The app `query` names, or why none does.
pub fn resolve<'a>(query: &str, entries: &'a [Entry]) -> Result<&'a Entry, String> {
    let q = query.trim().to_lowercase();
    if q.is_empty() || q.len() > 200 || q.contains(['/', '\0']) {
        return Err(format!("open_not_found: no app called {query:?}"));
    }
    let q = q.strip_suffix(".desktop").unwrap_or(&q);
    let levels: [&dyn Fn(&Entry) -> bool; 4] = [
        &|e| e.id.to_lowercase() == q,
        &|e| e.id.to_lowercase().rsplit('.').next() == Some(q),
        &|e| e.program == q,
        &|e| e.name.to_lowercase() == q,
    ];
    for matches in levels {
        let hits: Vec<&Entry> = entries.iter().filter(|e| matches(e)).collect();
        match hits.as_slice() {
            [] => {}
            [one] => return Ok(one),
            many => {
                let ids: Vec<&str> = many.iter().map(|e| e.id.as_str()).collect();
                return Err(format!(
                    "open_ambiguous: {query:?} names {} apps; use one id: {}",
                    many.len(),
                    ids.join(", ")
                ));
            }
        }
    }
    Err(format!("open_not_found: no installed app called {query:?}"))
}

/// The applications folders, most specific first (XDG base directories, plus
/// the usual Flatpak exports when the desktop leaves them out).
pub fn app_dirs(env: &dyn Fn(&str) -> Option<String>) -> Vec<PathBuf> {
    let home = env("HOME").filter(|h| !h.is_empty());
    let mut data: Vec<PathBuf> = Vec::new();
    match env("XDG_DATA_HOME").filter(|d| Path::new(d).is_absolute()) {
        Some(d) => data.push(d.into()),
        None => data.extend(home.as_ref().map(|h| Path::new(h).join(".local/share"))),
    }
    let dirs = env("XDG_DATA_DIRS").filter(|d| !d.is_empty());
    data.extend(
        dirs.as_deref()
            .unwrap_or("/usr/local/share:/usr/share")
            .split(':')
            .filter(|d| Path::new(d).is_absolute())
            .map(PathBuf::from),
    );
    data.push("/var/lib/flatpak/exports/share".into());
    data.extend(home.map(|h| Path::new(&h).join(".local/share/flatpak/exports/share")));
    let mut seen = HashSet::new();
    data.into_iter()
        .map(|d| d.join("applications"))
        .filter(|d| seen.insert(d.clone()))
        .collect()
}

/// Every launchable entry. An id in an earlier folder hides the same id later.
pub fn load(dirs: &[PathBuf]) -> Vec<Entry> {
    let mut seen = HashSet::new();
    let mut out = Vec::new();
    for dir in dirs {
        let Ok(list) = fs::read_dir(dir) else { continue };
        let mut files: Vec<PathBuf> = list.flatten().map(|f| f.path()).collect();
        files.sort();
        for path in files {
            let Some(id) = path
                .file_name()
                .and_then(|f| f.to_str())
                .and_then(|f| f.strip_suffix(".desktop"))
            else {
                continue;
            };
            if !seen.insert(id.to_string()) {
                continue;
            }
            if let Some(e) = fs::read_to_string(&path).ok().and_then(|t| parse(id, &path, &t)) {
                out.push(e);
            }
        }
    }
    out
}

pub struct DesktopLauncher;

impl Launcher for DesktopLauncher {
    fn open(&mut self, name: &str) -> Result<&'static str, String> {
        let dirs = app_dirs(&|k| std::env::var(k).ok());
        let entries = load(&dirs);
        let entry = resolve(name, &entries)?;
        start(entry)
    }
}

fn start(entry: &Entry) -> Result<&'static str, String> {
    let attempts: [(&'static str, &str, &std::ffi::OsStr); 2] = [
        ("gio-launch", "gio", entry.path.as_os_str()),
        ("gtk-launch", "gtk-launch", entry.id.as_ref()),
    ];
    for (via, program, arg) in attempts {
        let mut cmd = Command::new(program);
        if program == "gio" {
            cmd.arg("launch");
        }
        let child = cmd
            .arg(arg)
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .spawn();
        match child {
            Ok(mut child) => {
                // Reaped in the background: the launcher exits once the app is up.
                std::thread::spawn(move || {
                    let _ = child.wait();
                });
                return Ok(via);
            }
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => continue,
            Err(e) => return Err(format!("open_failed: {program}: {e}")),
        }
    }
    Err("open_failed: neither gio nor gtk-launch is installed".into())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn entry(id: &str, name: &str, exec: &str) -> Entry {
        let text = format!("[Desktop Entry]\nType=Application\nName={name}\nExec={exec}\n");
        parse(id, Path::new(&format!("/usr/share/applications/{id}.desktop")), &text).unwrap()
    }

    fn apps() -> Vec<Entry> {
        vec![
            entry("org.kde.kcalc", "KCalc", "kcalc %u"),
            entry("org.gnome.Calculator", "Calculator", "gnome-calculator"),
            entry("firefox", "Firefox Web Browser", "/usr/lib64/firefox/firefox %u"),
            entry("org.mozilla.firefox", "Firefox", "env MOZ_ENABLE_WAYLAND=1 firefox %u"),
            entry("org.kde.dolphin", "Dolphin", "dolphin %u"),
        ]
    }

    #[test]
    fn parses_only_plain_listed_applications() {
        let p = Path::new("/x.desktop");
        assert!(parse("a", p, "[Desktop Entry]\nType=Application\nName=A\nExec=a\nNoDisplay=true\n").is_none());
        assert!(parse("a", p, "[Desktop Entry]\nType=Application\nName=A\nExec=a\nHidden=true\n").is_none());
        assert!(parse("a", p, "[Desktop Entry]\nType=Link\nName=A\nURL=http://x\n").is_none());
        assert!(parse("a", p, "[Desktop Entry]\nType=Application\nName=A\n").is_none(), "no Exec");
        // Keys of another group, such as an action's Exec and Name, are not the app's.
        let text = "[Desktop Entry]\nType=Application\nName=A\nExec=a\n[Desktop Action new]\nName=New\nExec=b\n";
        let e = parse("a", p, text).unwrap();
        assert_eq!((e.name.as_str(), e.program.as_str()), ("A", "a"));
    }

    #[test]
    fn program_skips_env_prefixes_and_paths() {
        assert_eq!(program("env A=1 B=2 Firefox %u").as_deref(), Some("firefox"));
        assert_eq!(program("/usr/bin/KCalc").as_deref(), Some("kcalc"));
        assert_eq!(program("\"/opt/My App/run\" --x").as_deref(), Some("run"));
        assert_eq!(program("").as_deref(), None);
    }

    #[test]
    fn matches_by_id_then_program_then_name() {
        let apps = apps();
        assert_eq!(resolve("kcalc", &apps).unwrap().id, "org.kde.kcalc");
        assert_eq!(resolve("KCalc", &apps).unwrap().id, "org.kde.kcalc");
        assert_eq!(resolve("org.kde.kcalc.desktop", &apps).unwrap().id, "org.kde.kcalc");
        assert_eq!(resolve("gnome-calculator", &apps).unwrap().id, "org.gnome.Calculator");
        assert_eq!(resolve("Calculator", &apps).unwrap().id, "org.gnome.Calculator");
        assert_eq!(resolve("Dolphin", &apps).unwrap().id, "org.kde.dolphin");
        // An id beats a name: "firefox" is the id of one app and the program of both.
        assert_eq!(resolve("firefox", &apps).unwrap().id, "firefox");
    }

    #[test]
    fn two_apps_at_one_level_refuse_and_unknown_names_are_not_found() {
        let apps = apps();
        // Both Firefox entries have the program `firefox`, but the whole id wins first.
        assert_eq!(resolve("org.mozilla.firefox", &apps).unwrap().id, "org.mozilla.firefox");
        assert_eq!(resolve("Firefox", &apps).unwrap().id, "firefox");
        let dup = vec![entry("a.one", "Notes", "one"), entry("b.two", "Notes", "two")];
        let e = resolve("notes", &dup).unwrap_err();
        assert!(e.starts_with("open_ambiguous") && e.contains("a.one") && e.contains("b.two"), "{e}");
        let tail = vec![entry("a.notes", "One", "one"), entry("b.notes", "Two", "two")];
        assert!(resolve("notes", &tail).unwrap_err().starts_with("open_ambiguous"));
        assert!(resolve("nothing", &apps).unwrap_err().starts_with("open_not_found"));
    }

    #[test]
    fn paths_and_odd_names_never_resolve() {
        let apps = apps();
        for q in ["", "  ", "/usr/bin/kcalc", "../kcalc", "a/b", "kcalc\0"] {
            assert!(resolve(q, &apps).unwrap_err().starts_with("open_not_found"), "{q:?}");
        }
    }

    #[test]
    fn folders_follow_xdg_and_an_earlier_id_hides_a_later_one() {
        let env = |k: &str| match k {
            "HOME" => Some("/home/u".to_string()),
            "XDG_DATA_DIRS" => Some("/usr/share:/usr/local/share".to_string()),
            _ => None,
        };
        let dirs = app_dirs(&env);
        assert_eq!(dirs[0], Path::new("/home/u/.local/share/applications"));
        assert!(dirs.contains(&PathBuf::from("/usr/share/applications")));
        assert!(dirs.contains(&PathBuf::from("/var/lib/flatpak/exports/share/applications")));

        let tmp = std::env::temp_dir().join(format!("ff-launch-{}", std::process::id()));
        let (a, b) = (tmp.join("a"), tmp.join("b"));
        fs::create_dir_all(&a).unwrap();
        fs::create_dir_all(&b).unwrap();
        let app = |name: &str| format!("[Desktop Entry]\nType=Application\nName={name}\nExec=x\n");
        fs::write(a.join("x.desktop"), app("Mine")).unwrap();
        fs::write(b.join("x.desktop"), app("System")).unwrap();
        fs::write(b.join("notes.txt"), "not an entry").unwrap();
        let loaded = load(&[a, b]);
        fs::remove_dir_all(&tmp).unwrap();
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].name, "Mine");
    }
}
