//! `open "NAME"` in drive mode: an installed app, a folder or a link.
//!
//! An app comes only from the desktop's own menu entries (`.desktop` files),
//! so a name can never run a command, and a path opens only when it is a
//! folder. A link is http, https or a mail draft and goes to `xdg-open`.
//! The brain's safety gate has seen the line before it gets here.

use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use serde_json::{Value, json};

pub const NOT_FOUND: &str = "open_not_found";

/// The part of a menu entry that finds and starts an app.
#[derive(Debug, Clone, PartialEq, Default)]
pub struct Entry {
    /// The file name without `.desktop`.
    pub id: String,
    pub name: String,
    /// Translated names and the generic one ("Web Browser").
    pub other_names: Vec<String>,
    pub exec: String,
}

/// Read one `.desktop` file. None: not an app a user finds in the menu.
pub fn parse_entry(id: &str, text: &str) -> Option<Entry> {
    let mut entry = Entry {
        id: id.to_string(),
        ..Default::default()
    };
    let mut inside = false;
    for line in text.lines() {
        let line = line.trim();
        if line.starts_with('[') {
            inside = line == "[Desktop Entry]";
            continue;
        }
        let Some((key, value)) = line.split_once('=').filter(|_| inside) else {
            continue;
        };
        let (key, value) = (key.trim(), value.trim());
        match key {
            "Type" if value != "Application" => return None,
            // A terminal program needs a terminal around it.
            "NoDisplay" | "Hidden" | "Terminal" if value == "true" => return None,
            "Name" => entry.name = value.to_string(),
            "Exec" => entry.exec = value.to_string(),
            _ if key.starts_with("Name[") || key.starts_with("GenericName") => {
                entry.other_names.push(value.to_string());
            }
            _ => {}
        }
    }
    (!entry.name.is_empty() && !entry.exec.is_empty()).then_some(entry)
}

/// The program and arguments of an `Exec` value, without its field codes
/// (`%u`, `%F`): the app is started with nothing to open.
pub fn command_line(exec: &str) -> Option<Vec<String>> {
    let mut out: Vec<String> = Vec::new();
    let mut word: Option<String> = None;
    let mut quoted = false;
    // Desktop files escape a backslash once more than the quoting does.
    let exec = exec.replace("\\\\", "\\");
    let mut chars = exec.chars();
    while let Some(c) = chars.next() {
        match c {
            '"' => {
                quoted = !quoted;
                word.get_or_insert_default();
            }
            '\\' if quoted => word.get_or_insert_default().push(chars.next()?),
            c if c.is_whitespace() && !quoted => out.extend(word.take()),
            '%' if !quoted => {
                if chars.next()? == '%' {
                    word.get_or_insert_default().push('%');
                }
            }
            c => word.get_or_insert_default().push(c),
        }
    }
    if quoted {
        return None;
    }
    out.extend(word);
    (!out.is_empty()).then_some(out)
}

/// The entry the user means by `name`: the best kind of match wins, and
/// within a kind the shortest name ("Chrome" is Google Chrome, not Chrome
/// Remote Desktop).
pub fn find<'a>(entries: &'a [Entry], name: &str) -> Option<&'a Entry> {
    let want = name.trim().to_lowercase();
    if want.is_empty() {
        return None;
    }
    let rank = |e: &Entry| {
        let own = e.name.to_lowercase();
        let id = e.id.to_lowercase();
        let program = command_line(&e.exec)
            .and_then(|c| Path::new(&c[0]).file_name().map(|f| f.to_string_lossy().to_lowercase()));
        if own == want {
            Some(0)
        } else if e.other_names.iter().any(|n| n.to_lowercase() == want) {
            Some(1)
        } else if id == want || id.rsplit('.').next() == Some(&want) || program.as_deref() == Some(&want) {
            Some(2)
        } else if has_words(&own, &want) {
            Some(3)
        } else {
            None
        }
    };
    entries
        .iter()
        .filter_map(|e| rank(e).map(|r| ((r, e.name.len(), &e.id), e)))
        .min_by(|a, b| a.0.cmp(&b.0))
        .map(|(_, e)| e)
}

/// Whether the words of `want` stand next to each other in `name`.
fn has_words(name: &str, want: &str) -> bool {
    let words = |s: &str| s.split_whitespace().map(str::to_string).collect::<Vec<_>>();
    let (name, want) = (words(name), words(want));
    !want.is_empty() && name.windows(want.len()).any(|w| w == want)
}

/// Whether `target` is a link this client opens, and what the brain calls it.
pub fn link_kind(target: &str) -> Option<&'static str> {
    let low = target.to_ascii_lowercase();
    if target.chars().any(|c| c.is_control() || c.is_whitespace()) {
        None
    } else if low.starts_with("https://") || low.starts_with("http://") {
        Some("url")
    } else if low.starts_with("mailto:") {
        Some("draft")
    } else {
        None
    }
}

/// Folders people name without a path, and their `user-dirs.dirs` keys.
const FOLDERS: [(&str, &str); 7] = [
    ("desktop", "XDG_DESKTOP_DIR"),
    ("documents", "XDG_DOCUMENTS_DIR"),
    ("downloads", "XDG_DOWNLOAD_DIR"),
    ("music", "XDG_MUSIC_DIR"),
    ("pictures", "XDG_PICTURES_DIR"),
    ("videos", "XDG_VIDEOS_DIR"),
    ("public", "XDG_PUBLICSHARE_DIR"),
];

/// The folder `name` means: a path (`~/Projects`, `/srv`), "home", or one of
/// the user's own folders, which `user_dirs` may have moved or translated.
pub fn folder(name: &str, home: &Path, user_dirs: &str) -> Option<PathBuf> {
    let name = name.trim();
    if name == "~" || name.eq_ignore_ascii_case("home") {
        return Some(home.to_path_buf());
    }
    if let Some(rest) = name.strip_prefix("~/") {
        return Some(home.join(rest));
    }
    if name.starts_with('/') {
        return Some(PathBuf::from(name));
    }
    let (plain, key) = FOLDERS.iter().find(|(n, _)| name.eq_ignore_ascii_case(n))?;
    let set = user_dirs.lines().find_map(|line| {
        let value = line.trim().strip_prefix(key)?.strip_prefix('=')?.trim_matches('"');
        Some(match value.strip_prefix("$HOME/") {
            Some(rest) => home.join(rest),
            None => PathBuf::from(value),
        })
    });
    // English even where the desktop's language is not: "Downloads".
    let mut title = plain.to_string();
    title[..1].make_ascii_uppercase();
    Some(set.unwrap_or_else(|| home.join(title)))
}

/// Every menu entry, the user's own first: a file there replaces the
/// system's with the same id.
fn installed() -> Vec<Entry> {
    let var = |k: &str| std::env::var(k).ok().filter(|v| !v.is_empty());
    let home = std::env::home_dir().unwrap_or_default();
    let own = var("XDG_DATA_HOME").map_or_else(|| home.join(".local/share"), PathBuf::from);
    let system = var("XDG_DATA_DIRS").unwrap_or_else(|| "/usr/local/share:/usr/share".into());
    let mut roots = vec![own.clone(), own.join("flatpak/exports/share")];
    roots.extend(system.split(':').map(PathBuf::from));
    roots.push("/var/lib/flatpak/exports/share".into());
    let mut seen = std::collections::HashSet::new();
    let mut out = Vec::new();
    for root in roots {
        read_entries(&root.join("applications"), "", &mut seen, &mut out);
    }
    out
}

fn read_entries(dir: &Path, prefix: &str, seen: &mut std::collections::HashSet<String>, out: &mut Vec<Entry>) {
    let Ok(files) = std::fs::read_dir(dir) else { return };
    for file in files.flatten() {
        let name = file.file_name().to_string_lossy().into_owned();
        let path = file.path();
        if let Some(id) = name.strip_suffix(".desktop") {
            let id = format!("{prefix}{id}");
            // A hidden entry hides the system's own too, so it counts as seen.
            if seen.insert(id.clone())
                && let Ok(text) = std::fs::read_to_string(&path)
            {
                out.extend(parse_entry(&id, &text));
            }
        } else if prefix.is_empty() && file.file_type().is_ok_and(|t| t.is_dir()) {
            read_entries(&path, &format!("{name}-"), seen, out);
        }
    }
}

/// Start a program that outlives this client, without the client's own
/// variables (the brain's owner token is one of them).
fn start(program: &str, args: &[String]) -> Result<(), String> {
    use std::os::unix::process::CommandExt;
    let mut c = Command::new(program);
    c.args(args)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .process_group(0);
    if let Some(home) = std::env::home_dir() {
        c.current_dir(home);
    }
    for (name, _) in std::env::vars_os() {
        if name.to_string_lossy().starts_with("FREEFALL_") {
            c.env_remove(name);
        }
    }
    let mut child = c.spawn().map_err(|err| format!("open_failed: {program}: {err}"))?;
    // Nobody waits for it otherwise, and it would stay as a zombie.
    std::thread::spawn(move || child.wait());
    Ok(())
}

/// The session's opener.
pub fn open(target: &str) -> Result<Value, String> {
    if let Some(kind) = link_kind(target) {
        start("xdg-open", &[target.to_string()])?;
        return Ok(json!({"via": "open", "open": kind}));
    }
    let entries = installed();
    if let Some(entry) = find(&entries, target) {
        let line = command_line(&entry.exec).ok_or(NOT_FOUND)?;
        start(&line[0], &line[1..])?;
        return Ok(json!({"via": "open", "open": "app", "opened_app": entry.name}));
    }
    let home = std::env::home_dir().ok_or(NOT_FOUND)?;
    let config = std::env::var("XDG_CONFIG_HOME").map_or_else(|_| home.join(".config"), PathBuf::from);
    let user_dirs = std::fs::read_to_string(config.join("user-dirs.dirs")).unwrap_or_default();
    match folder(target, &home, &user_dirs) {
        Some(path) if path.is_dir() => {
            start("xdg-open", &[path.to_string_lossy().into_owned()])?;
            Ok(json!({"via": "open", "open": "folder"}))
        }
        _ => Err(NOT_FOUND.into()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn entry(id: &str, name: &str, generic: &str, exec: &str) -> Entry {
        let text = format!("[Desktop Entry]\nType=Application\nName={name}\nGenericName={generic}\nExec={exec}\n");
        parse_entry(id, &text).unwrap()
    }

    #[test]
    fn only_apps_from_the_menu_count() {
        let e = parse_entry(
            "org.kde.dolphin",
            "[Desktop Entry]\nName=Dolphin\nName[de]=Delfin\nExec=dolphin %u\nType=Application\n\
             [Desktop Action new]\nName=New Window\nExec=evil\n",
        )
        .unwrap();
        assert_eq!((e.name.as_str(), e.exec.as_str()), ("Dolphin", "dolphin %u"));
        assert_eq!(e.other_names, ["Delfin"]);
        for hidden in ["NoDisplay=true", "Hidden=true", "Terminal=true", "Type=Link"] {
            let text = format!("[Desktop Entry]\nName=X\nExec=x\n{hidden}\n");
            assert_eq!(parse_entry("x", &text), None, "{hidden}");
        }
        assert_eq!(parse_entry("x", "[Desktop Entry]\nName=X\n"), None, "no Exec");
    }

    #[test]
    fn exec_lines_lose_their_field_codes() {
        let line = |s: &str| command_line(s).unwrap();
        assert_eq!(line("firefox %u"), ["firefox"]);
        assert_eq!(line("env A=b app --x=100%% %F"), ["env", "A=b", "app", "--x=100%"]);
        assert_eq!(
            line(r#""/opt/My App/run" --name "a \\"b\\"" %U"#),
            ["/opt/My App/run", "--name", r#"a "b""#]
        );
        assert_eq!(command_line("\"open"), None);
        assert_eq!(command_line("%u"), None);
    }

    #[test]
    fn a_name_finds_the_app_the_user_means() {
        let all = [
            entry("chrome-remote", "Chrome Remote Desktop", "", "crd"),
            entry(
                "google-chrome",
                "Google Chrome",
                "Web Browser",
                "/usr/bin/google-chrome-stable %U",
            ),
            entry("org.mozilla.firefox", "Firefox Web Browser", "", "firefox %u"),
            entry("org.kde.dolphin", "Dolphin", "File Manager", "dolphin %u"),
            entry("systemsettings", "System Settings", "", "systemsettings"),
        ];
        let id = |name: &str| find(&all, name).map(|e| e.id.as_str());
        assert_eq!(id("dolphin"), Some("org.kde.dolphin"));
        assert_eq!(id("File Manager"), Some("org.kde.dolphin"));
        assert_eq!(id("firefox"), Some("org.mozilla.firefox"));
        assert_eq!(id("chrome"), Some("google-chrome"), "the shorter name");
        assert_eq!(id("Settings"), Some("systemsettings"));
        for none in ["", "olphi", "rm -rf /", "../dolphin"] {
            assert_eq!(id(none), None, "{none}");
        }
    }

    #[test]
    fn links_and_folders() {
        assert_eq!(link_kind("https://cnn.com"), Some("url"));
        assert_eq!(link_kind("mailto:a@example.com"), Some("draft"));
        for other in ["file:///etc", "javascript:x", "https://a b", "smb://x", "cnn.com"] {
            assert_eq!(link_kind(other), None, "{other}");
        }
        let home = Path::new("/home/u");
        let dirs = "XDG_DOWNLOAD_DIR=\"$HOME/Téléchargements\"\nXDG_MUSIC_DIR=\"/data/music\"\n";
        let at = |name: &str| folder(name, home, dirs).map(|p| p.to_string_lossy().into_owned());
        assert_eq!(at("Downloads").as_deref(), Some("/home/u/Téléchargements"));
        assert_eq!(at("music").as_deref(), Some("/data/music"));
        assert_eq!(at("documents").as_deref(), Some("/home/u/Documents"));
        assert_eq!(at("~/Projects").as_deref(), Some("/home/u/Projects"));
        assert_eq!(at("home").as_deref(), Some("/home/u"));
        assert_eq!(at("Projects"), None);
    }

    #[test]
    fn a_name_nobody_has_is_not_found() {
        assert_eq!(open("no such app 5f1d"), Err(NOT_FOUND.into()));
        assert_eq!(open("/etc/passwd"), Err(NOT_FOUND.into()), "a file is not a folder");
    }
}
