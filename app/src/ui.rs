//! The window. Every paint walks the state, draws it and records the clickable areas.
use crate::{gfx::{r, Gfx, F, R}, i18n::{self, k, message, tr, trf, LANGS}, store, worker::{self, Link, Shared, State}};
use serde_json::Value;
use std::{io::{Read, Seek, SeekFrom}, sync::{mpsc::Sender, Arc, Mutex}, time::{Duration, Instant}};
use windows::core::{w, HSTRING, PCWSTR};
use windows::Win32::Foundation::*;
use windows::Win32::Graphics::{Dwm::*, Gdi::*};
use windows::Win32::System::{LibraryLoader::GetModuleHandleW, Registry::*};
use windows::Win32::UI::{Controls::WM_MOUSELEAVE, HiDpi::*, Input::KeyboardAndMouse::*, Shell::{SetCurrentProcessExplicitAppUserModelID, ShellExecuteW}, WindowsAndMessaging::*};

struct Theme {
    dark: bool,
    bg: u32,
    panel: u32,
    raised: u32,
    hover: u32,
    line: u32,
    text: u32,
    dim: u32,
    accent: u32,
    on_accent: u32,
    ok: u32,
    warn: u32,
    err: u32,
}

const DARK: Theme = Theme { dark: true, bg: 0x15171C, panel: 0x1D2027, raised: 0x2A2E37, hover: 0x383D49, line: 0x2C313B, text: 0xECEEF2, dim: 0x9CA3B0, accent: 0x22B8DA, on_accent: 0x04222B, ok: 0x4CC38A, warn: 0xF0B429, err: 0xF5777B };
const LIGHT: Theme = Theme { dark: false, bg: 0xF1F3F6, panel: 0xFFFFFF, raised: 0xE8EBF0, hover: 0xD9DDE5, line: 0xDCE0E7, text: 0x1A1D23, dim: 0x59616E, accent: 0x007A9C, on_accent: 0xFFFFFF, ok: 0x1A7A48, warn: 0x8F6000, err: 0xC22F38 };

fn theme() -> &'static Theme {
    // To try a theme without changing the one in Windows
    match std::env::var("CAFEDECKPILOT_THEME").as_deref() {
        Ok("light") => return &LIGHT,
        Ok("dark") => return &DARK,
        _ => {}
    }
    let (mut v, mut n) = (0u32, 4u32);
    let e = unsafe { RegGetValueW(HKEY_CURRENT_USER, w!("Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"), w!("AppsUseLightTheme"), RRF_RT_REG_DWORD, None, Some(&mut v as *mut _ as *mut _), Some(&mut n)) };
    if e.is_ok() && v == 1 { &LIGHT } else { &DARK }
}

#[derive(Clone, PartialEq)]
enum Act {
    Screen(bool),
    Live,
    Tab(usize),
    Cmd(Vec<String>),
    /// Asks for a second click
    Risky(Vec<String>),
    Image,
    Open(String),
    Folder,
    Dir(String),
    /// None: same as the console
    Lang(Option<usize>),
    /// Opens or closes a list of options of the Apps tab: SORT or GROUP
    Menu(usize),
    /// Picks an option of that list: by type or not
    Pick(usize, bool),
    /// Closes or opens a group of apps, by its type
    Fold(usize),
    Scroll,
}

const SORT: usize = 0;
const GROUP: usize = 1;
/// Where each choice is saved in config.json
const VIEW_KEYS: [&str; 2] = ["apps_sort", "apps_group"];
/// Names of the types in config.json, for the groups left closed. Same order as app_type.
const FOLD_KEY: &str = "apps_closed";
const TYPES: [&str; 5] = ["open", "usb", "disc", "console", "other"];

const LOG_TAB: usize = 3;
const LANG_TAB: usize = 4;

struct Hit {
    area: R,
    act: Act,
}

struct Event {
    id: String,
    ms: u64,
    at: String,
    who: String,
    cmd: String,
    state: String,
    secs: f64,
    text: String,
    file: String,
}

struct App {
    hwnd: HWND,
    g: Gfx,
    t: &'static Theme,
    state: State,
    tx: Sender<Vec<String>>,
    scale: f32,
    hits: Vec<Hit>,
    mouse: (f32, f32),
    down: Option<Act>,
    focus: Option<Act>,
    confirm: Option<(Act, Instant)>,
    tab: usize,
    scroll: [f32; 5],
    scroll_max: f32,
    list: R,
    image: R,
    drag: Option<f32>,
    events: Vec<Event>,
    tail: u64,
    ticks: u32,
    lang: usize,
    /// Language picked by the user, if any
    picked: Option<usize>,
    /// Sort and group the apps by type
    by_type: [bool; 2],
    /// Groups of apps that are closed
    folded: [bool; 5],
    menu: Option<usize>,
    menu_area: R,
}

/// Types of the Apps tab, in the order they are shown: open now, USB drive, disc, console storage
fn app_type(on: &str, open: bool) -> usize {
    match on {
        _ if open => 0,
        "usb" => 1,
        "odd" => 2,
        "mlc" => 3,
        _ => 4,
    }
}

fn read_folded(v: &Value) -> [bool; 5] {
    TYPES.map(|t| v.as_array().is_some_and(|a| a.iter().any(|x| x == t)))
}

/// Null when every group is open, so nothing is left in the settings
fn save_folded(f: &[bool; 5]) -> Value {
    let v: Vec<Value> = TYPES.iter().zip(f).filter(|x| *x.1).map(|x| (*x.0).into()).collect();
    if v.is_empty() { Value::Null } else { v.into() }
}

/// Order of the apps, with their type. The list already comes sorted by name, and that order is kept inside each type.
fn app_order(types: impl Iterator<Item = usize>, by_type: bool) -> Vec<(usize, usize)> {
    let mut v: Vec<(usize, usize)> = types.enumerate().collect();
    if by_type {
        v.sort_by_key(|x| x.1);
    }
    v
}

fn cmd(s: &str) -> Vec<String> {
    s.split(' ').map(String::from).collect()
}

fn button_name(b: &str) -> String {
    match b.to_uppercase().as_str() {
        "LEFT" => "←".into(),
        "RIGHT" => "→".into(),
        "UP" => "↑".into(),
        "DOWN" => "↓".into(),
        "PLUS" => "+".into(),
        "MINUS" => "−".into(),
        o => o.into(),
    }
}

/// Who asked for it. The names of agents are shown as they are.
fn who_name(w: &str) -> &str {
    match w {
        "user" => tr("You"),
        "terminal" => tr("Terminal"),
        o => o,
    }
}

/// Turns a command into a sentence
fn describe(c: &str, s: &Shared) -> String {
    let a: Vec<&str> = c.split(' ').collect();
    let title = |id: &str| s.titles.iter().find(|t| t.id.eq_ignore_ascii_case(id)).map_or(id.to_string(), |t| t.name.clone());
    match a[0] {
        "press" => {
            let end = a.iter().position(|x| *x == "--ms").unwrap_or(a.len());
            trf("Press {0}", &[&a[1..end].iter().map(|b| button_name(b)).collect::<Vec<_>>().join(" + ")])
        }
        "touch" if a.len() > 2 => trf("Touch the screen at {0}, {1}", &[&a[1], &a[2]]),
        "stick" if a.len() > 3 && a[1] == "l" => trf("Move the left stick to {0}, {1}", &[&a[2], &a[3]]),
        "stick" if a.len() > 3 => trf("Move the right stick to {0}, {1}", &[&a[2], &a[3]]),
        "launch" if a.len() > 1 => trf("Open {0}", &[&title(a[1])]),
        "shot" if a.get(1) == Some(&"gamepad") => tr("Capture the GamePad").into(),
        "shot" => tr("Capture the TV").into(),
        "status" => tr("Check the status").into(),
        "titles" => tr("Read the app list").into(),
        "log" => tr("Read the console log").into(),
        "menu" => tr("Go back to the Wii U Menu").into(),
        "reboot" => tr("Restart the console").into(),
        "shutdown" => tr("Turn off the console").into(),
        "find" => tr("Find the console on the network").into(),
        "update" => tr("Update the console plugin").into(),
        "setup" => tr("Prepare the SD card").into(),
        "ls" | "tree" => trf("Look at the folder {0}", &[a.get(1).unwrap_or(&"/")]),
        "get" if c.len() > 4 => trf("Copy {0} to the PC", &[&c[4..].rsplit('/').next().unwrap_or("")]),
        _ => c.into(),
    }
}

/// What each known system folder is
fn about(path: &str, s: &Shared) -> Option<String> {
    let known = match path {
        "/slc" => k("Wii U base system"),
        "/mlc" => k("Internal storage: games and saves"),
        "/usb" => k("USB drive with games"),
        "/slccmpt" => k("Wii mode storage"),
        "/disc" => k("Inserted game disc"),
        "/sd" => k("SD card"),
        "/mlc/sys" => k("System"),
        "/mlc/usr" | "/usb/usr" => k("Your games and saves"),
        "/mlc/sys/title" | "/slc/sys/title" => k("System apps and data"),
        "/mlc/sys/update" => k("Update downloads"),
        "/mlc/usr/title" | "/usb/usr/title" => k("Installed games and apps"),
        "/mlc/usr/save" | "/usb/usr/save" => k("Saved games"),
        "/mlc/usr/boss" => k("SpotPass content"),
        "/mlc/usr/import" => k("Unfinished installations"),
        "/mlc/usr/packages" => k("Downloaded packages"),
        "/mlc/usr/tmp" | "/slc/tmp" | "/slccmpt/tmp" => k("Temporary files"),
        "/mlc/usr/save/system" => k("System app data"),
        "/mlc/usr/save/system/act" => k("User accounts (never copied)"),
        "/slc/sys/config" => k("System settings (never copied)"),
        "/slc/sys/security" => k("Security keys (never copied)"),
        "/slc/sys/rights" => k("Licenses (never copied)"),
        "/slc/sys/logs" => k("System error logs"),
        "/slc/sys/proc" => k("Process preferences and data"),
        "/slccmpt/title" => k("Wii mode channels and data"),
        "/slccmpt/shared1" | "/slccmpt/shared2" => k("Wii mode shared data"),
        "/slccmpt/ticket" => k("Wii mode licenses (never copied)"),
        _ => "",
    };
    if !known.is_empty() {
        return Some(tr(known).into());
    }
    let p: Vec<&str> = path.split('/').collect();
    let name = *p.last()?;
    let hex = |x: &str| x.len() == 8 && x.bytes().all(|b| b.is_ascii_hexdigit());
    if !hex(name) {
        return None;
    }
    let parent = p[p.len() - 2];
    if hex(parent) {
        // Updates and DLC share the second half with their game
        let full = format!("{parent}{name}");
        return s.titles.iter().find(|t| t.id.eq_ignore_ascii_case(&full)).or_else(|| s.titles.iter().find(|t| t.id.len() == 16 && t.id[8..].eq_ignore_ascii_case(name))).map(|t| t.name.clone());
    }
    let kind = match name.to_lowercase().as_str() {
        "00050000" => k("Games and apps"),
        "00050002" => k("Demos"),
        "0005000c" => k("Downloadable content"),
        "0005000e" => k("Game updates"),
        "00050010" => k("System apps"),
        "0005001b" => k("System data"),
        "00050030" => k("HOME Menu apps"),
        "00000001" => k("Wii mode system"),
        "00010001" => k("Wii channels"),
        "00010002" => k("Wii system channels"),
        "00010008" => k("Hidden Wii channels"),
        _ => return None,
    };
    Some(tr(kind).into())
}

fn protected(id: &str) -> bool {
    id.len() == 16 && (id.starts_with("0005001010047") || id.starts_with("0005001010062"))
}

impl App {
    // ---- Activity shared with the terminal ----
    fn read_activity(&mut self) -> bool {
        let Ok(mut f) = std::fs::File::open(store::activity_path()) else { return false };
        let len = f.metadata().map_or(0, |m| m.len());
        if len == self.tail {
            return false;
        }
        if len < self.tail {
            self.tail = 0; // the file was rotated
        }
        let mut buf = Vec::new();
        if f.seek(SeekFrom::Start(self.tail)).is_err() || f.read_to_end(&mut buf).is_err() {
            return false;
        }
        // Complete lines only; the rest is read next time
        let end = buf.iter().rposition(|b| *b == b'\n').map_or(0, |i| i + 1);
        self.tail += end as u64;
        for l in String::from_utf8_lossy(&buf[..end]).lines() {
            let Ok(v) = serde_json::from_str::<Value>(l) else { continue };
            let s = |k: &str| v[k].as_str().unwrap_or("").to_string();
            match s("state").as_str() {
                "start" | "note" => {
                    // Opening an app is not over until it is checked: nothing to capture meanwhile
                    if s("state") == "start" && s("cmd").starts_with("launch ") && store::epoch_ms().saturating_sub(v["ms"].as_u64().unwrap_or(0)) < 20_000 {
                        self.state.lock().unwrap().pause_until = Some(Instant::now() + Duration::from_secs(80));
                    }
                    self.events.push(Event { id: s("id"), ms: v["ms"].as_u64().unwrap_or(0), at: s("at"), who: s("who"), cmd: s("cmd"), state: s("state"), secs: 0.0, text: s("text"), file: String::new() })
                }
                st => {
                    if let Some(e) = self.events.iter_mut().rev().find(|e| e.id == s("id") && e.state == "start") {
                        e.state = st.into();
                        e.secs = v["secs"].as_f64().unwrap_or(0.0);
                        e.text = s("text");
                        e.file = s("file");
                        if e.cmd.starts_with("launch ") {
                            self.state.lock().unwrap().pause_until = None;
                        }
                        // There is nothing to capture while apps are switching: asking would only fill the console log with errors
                        if st == "ok" && store::epoch_ms().saturating_sub(e.ms) < 20_000 && matches!(e.cmd.split(' ').next(), Some("menu" | "reboot" | "shutdown")) {
                            self.state.lock().unwrap().pause_until = Some(Instant::now() + Duration::from_secs(9));
                        }
                    }
                }
            }
        }
        let extra = self.events.len().saturating_sub(300);
        self.events.drain(..extra);
        end > 0
    }

    fn running(&self) -> Option<&Event> {
        let now = store::epoch_ms();
        self.events.iter().rev().find(|e| e.state == "start" && now.saturating_sub(e.ms) < 180_000)
    }

    /// The new plugin is already on the SD card, but the console has not been restarted
    fn updated(&self) -> bool {
        let last = self.events.iter().rev().find(|e| e.state == "ok" && (e.cmd == "reboot" || e.cmd.starts_with("update")));
        last.is_some_and(|e| e.cmd != "reboot" && store::epoch_ms().saturating_sub(e.ms) < 3_600_000)
    }

    /// It is normal to lose the connection for a moment after a restart or when switching apps
    fn transition(&self, link: &Link) -> Option<&'static str> {
        let old = *link == Link::Old;
        if !old && self.running().is_some_and(|e| e.cmd.starts_with("launch ")) {
            return Some(tr("Switching apps…"));
        }
        let e = self.events.iter().rev().find(|e| e.state == "ok" && matches!(e.cmd.split(' ').next(), Some("reboot" | "launch" | "menu" | "shutdown")))?;
        after(&e.cmd, store::epoch_ms().saturating_sub(e.ms), old)
    }

    // ---- Pieces ----
    fn hover(&self, a: R) -> bool {
        // What is under an open list of options does not react
        self.drag.is_none() && a.has(self.mouse.0, self.mouse.1) && !(self.menu.is_some() && self.menu_area.has(self.mouse.0, self.mouse.1))
    }

    fn hit(&mut self, area: R, act: Act) {
        self.hits.push(Hit { area, act });
    }

    fn focus_ring(&self, a: R, radius: f32, act: &Act) {
        if self.focus.as_ref() == Some(act) {
            self.g.frame(a.inset(-2.0), radius + 2.0, 2.0, self.t.accent);
        }
    }

    fn asking(&self, act: &Act) -> bool {
        self.confirm.as_ref().map_or(false, |(a, t)| a == act && t.elapsed() < Duration::from_secs(4))
    }

    /// Width a button needs for its icon and label, also while it asks "Sure?"
    fn button_width(&self, label: &str) -> f32 {
        (self.g.width(label, F::Strong) + 46.0).max(self.g.width(tr("Sure?"), F::Strong) + 20.0)
    }

    fn button(&mut self, a: R, label: &str, icon: &str, act: Act, on: bool, primary: bool) {
        let t = self.t;
        let ask = self.asking(&act);
        let (bg, fg) = if !on {
            (t.panel, t.dim)
        } else if ask {
            (t.err, if t.dark { 0x2B0709 } else { 0xFFFFFF })
        } else if primary {
            (t.accent, t.on_accent)
        } else {
            (if self.hover(a) { t.hover } else { t.raised }, t.text)
        };
        self.g.fill(a, 7.0, bg);
        if !on {
            self.g.frame(a.inset(0.5), 7.0, 1.0, t.line);
        }
        let label = if ask { tr("Sure?") } else { label };
        if icon.is_empty() || ask {
            self.g.text(label, F::Strong, a, fg, 1);
        } else if label.is_empty() {
            self.g.text(icon, F::Icon, a, fg, 1);
        } else {
            self.g.text(icon, F::IconSmall, r(a.x + 11.0, a.y, 16.0, a.h), fg, 0);
            self.g.text(label, F::Strong, r(a.x + 32.0, a.y, a.w - 38.0, a.h), fg, 0);
        }
        self.focus_ring(a, 7.0, &act);
        if on {
            self.hit(a, act);
        }
    }

    fn header(&mut self, s: &Shared, w: f32) {
        let t = self.t;
        let online = s.link == Link::Online;
        let moving = if online { None } else { self.transition(&s.link) };
        let st = |k: &str| s.status[k].as_str().unwrap_or("").to_string();
        let (dot, title, sub) = match &s.link {
            Link::Online => {
                let battery = match s.status["gamepad_battery"].as_i64().unwrap_or(0) {
                    1..=2 => format!("  ·  {}", tr("GamePad battery low")),
                    _ => String::new(),
                };
                let view = match s.status["view_reason"].as_str() {
                    _ if s.status["view_only"] != true => String::new(),
                    Some("paused") => format!("  ·  {}", tr("Control paused")),
                    _ => format!("  ·  {}", tr("View only")),
                };
                (t.ok, st("title"), format!("{}  ·  {}{battery}{view}", trf("Connected at {0}", &[&s.host]), trf("System {0}", &[&st("system")])))
            }
            _ if moving.is_some() => (t.warn, moving.unwrap().to_string(), tr("The connection comes back on its own").into()),
            Link::Old if self.updated() => (t.warn, tr("Plugin updated").into(), tr("Restart to use the new plugin").into()),
            Link::Old => (t.warn, tr("The plugin needs an update").into(), format!("{}  ·  {}", trf("Connected at {0}", &[&s.host]), tr("Not encrypted"))),
            Link::Searching => (t.warn, tr("Connecting…").into(), tr("Waiting for the console").into()),
            Link::Offline(e) => (t.err, tr("Not connected").into(), {
                let e = message(e);
                let mut c = e.chars();
                c.next().map_or(String::new(), |f| f.to_uppercase().collect::<String>() + c.as_str())
            }),
        };
        // Labels change length with the language: the buttons are measured and placed from the right
        let busy = !online && self.running().map_or(false, |e| e.cmd == "find" || e.cmd.starts_with("update"));
        let row: Vec<(&str, &str, Act, bool, bool)> = if online {
            vec![
                (tr("Menu"), "\u{E80F}", Act::Risky(cmd("menu")), true, false),
                (tr("Restart"), "\u{E72C}", Act::Risky(cmd("reboot")), true, false),
                (tr("Turn off"), "\u{E7E8}", Act::Risky(cmd("shutdown")), true, false),
            ]
        } else if s.link == Link::Old && moving.is_none() {
            let done = self.updated();
            vec![
                (if busy { tr("Updating…") } else { tr("Update") }, "\u{E896}", Act::Cmd(cmd("update")), !busy, !busy && !done),
                (tr("Restart"), "\u{E72C}", Act::Risky(cmd("reboot")), !busy, done),
            ]
        } else {
            vec![(if busy { tr("Searching…") } else { tr("Find console") }, "\u{E721}", Act::Cmd(cmd("find")), !busy, !busy)]
        };
        let widths: Vec<f32> = row.iter().map(|b| self.button_width(b.0)).collect();
        let buttons = widths.iter().map(|w| w + 8.0).sum::<f32>() + 34.0 + 16.0;
        self.g.fill(r(18.0, 23.0, 10.0, 10.0), 5.0, dot);
        self.g.text(if title.is_empty() { tr("Untitled app") } else { &title }, F::Title, r(38.0, 12.0, w - buttons - 60.0, 26.0), t.text, 0);
        self.g.text(&sub, F::Small, r(38.0, 37.0, w - buttons - 60.0, 18.0), t.dim, 0);
        let mut x = w - buttons;
        self.button(r(x, 16.0, 34.0, 34.0), "", "\u{E774}", Act::Tab(LANG_TAB), true, false);
        x += 42.0;
        for ((label, icon, act, on, primary), bw) in row.into_iter().zip(widths) {
            self.button(r(x, 16.0, bw, 34.0), label, icon, act, on, primary);
            x += bw + 8.0;
        }
    }

    fn viewer(&mut self, s: &Shared, a: R) {
        let t = self.t;
        // Screen selector
        let seg = r(a.x, a.y, 176.0, 34.0);
        self.g.fill(seg, 8.0, t.raised);
        for (i, (label, pad)) in [("GamePad", true), ("TV", false)].into_iter().enumerate() {
            let b = r(seg.x + 3.0 + i as f32 * 85.0, seg.y + 3.0, 85.0, 28.0);
            let on = s.gamepad == pad;
            if on {
                self.g.fill(b, 6.0, t.accent);
            } else if self.hover(b) {
                self.g.fill(b, 6.0, t.hover);
            }
            self.g.text(label, F::Strong, b, if on { t.on_accent } else { t.text }, 1);
            self.focus_ring(b, 6.0, &Act::Screen(pad));
            self.hit(b, Act::Screen(pad));
        }
        self.button(r(a.right() - 34.0, a.y, 34.0, 34.0), "", "\u{E8B7}", Act::Folder, true, false);
        self.button(r(a.right() - 76.0, a.y, 34.0, 34.0), "", "\u{E722}", Act::Cmd(cmd(if s.gamepad { "shot gamepad" } else { "shot tv" })), s.link == Link::Online, false);
        let lw = self.g.width(tr("Live"), F::Body) + 8.0;
        let live = r(a.right() - 88.0 - lw - 38.0, a.y, lw + 38.0, 34.0);
        let sw = r(live.x + lw, live.y + 7.0, 38.0, 20.0);
        self.g.text(tr("Live"), F::Body, r(live.x, live.y, lw, 34.0), t.text, 0);
        self.g.fill(sw, 10.0, if s.live { t.accent } else { t.raised });
        if !s.live {
            self.g.frame(sw.inset(0.5), 10.0, 1.0, t.dim);
        }
        self.g.fill(r(if s.live { sw.right() - 17.0 } else { sw.x + 3.0 }, sw.y + 3.0, 14.0, 14.0), 7.0, if s.live { t.on_accent } else { t.dim });
        self.focus_ring(live, 7.0, &Act::Live);
        self.hit(live, Act::Live);

        // Console screen
        let v = r(a.x, a.y + 44.0, a.w, a.h - 44.0);
        self.g.fill(v, 10.0, t.panel);
        self.image = R::default();
        let frame = s.frame.as_ref().filter(|f| f.gamepad == s.gamepad && s.link == Link::Online);
        if let Some(f) = frame {
            let k = ((v.w - 2.0) / 16.0).min((v.h - 2.0) / 9.0);
            let (iw, ih) = (k * 16.0, k * 9.0);
            let to = r(v.x + (v.w - iw) / 2.0, v.y + (v.h - ih) / 2.0, iw, ih);
            self.g.image(s.frame_no, f.w, f.h, &f.bgra, to);
            if f.gamepad && s.status["view_only"] != true {
                self.image = to;
                self.hit(to, Act::Image);
                self.focus_ring(to, 2.0, &Act::Image);
            }
        } else {
            let (icon, msg) = if s.link == Link::Old && self.transition(&s.link).is_none() {
                ("\u{E72E}", if self.updated() { tr("Restart to use the new plugin") } else { tr("The plugin on the console is older and does not encrypt the connection. Update it and then restart the console.") }.to_string())
            } else if s.link != Link::Online {
                ("\u{E7F4}", tr("The console screen will appear here once it connects.").to_string())
            } else if !s.frame_error.is_empty() {
                ("\u{E7BA}", trf("No image: {0}", &[&message(&s.frame_error)]))
            } else {
                ("\u{E7F4}", tr("Receiving the image…").to_string())
            };
            let cy = v.y + v.h / 2.0;
            self.g.text(icon, F::Icon, r(v.x, cy - 34.0, v.w, 24.0), t.dim, 1);
            self.g.para(&msg, F::Body, v.x + 24.0, cy - 2.0, v.w - 48.0, Some(t.dim), true);
        }
    }

    fn pad(&mut self, s: &Shared, a: R) {
        let t = self.t;
        self.g.fill(a, 10.0, t.panel);
        let on = s.link == Link::Online && s.status["view_only"] != true;
        // Why the buttons do nothing, and what to do about it
        let why = match s.status["view_reason"].as_str() {
            _ if s.link != Link::Online || on => "",
            Some("paused") => tr("Control is paused because nobody used it for a while. Hold L, R and + on the GamePad to allow it."),
            Some("setting") => tr("The console only lets you watch. To change it, open the Aroma plugin menu on the console: CafeDeckPilot, PC access."),
            Some("system") => tr("This app could erase the console: from the PC you can only watch."),
            _ => "",
        };
        if !why.is_empty() {
            let h = self.g.para(why, F::Body, 0.0, 0.0, a.w - 48.0, None, true);
            let y = a.y + (a.h - h - 30.0) / 2.0;
            self.g.text("\u{E72E}", F::Icon, r(a.x, y, a.w, 24.0), t.dim, 1);
            self.g.para(why, F::Body, a.x + 24.0, y + 30.0, a.w - 48.0, Some(t.text), true);
            return;
        }
        let y = a.y + (a.h - 128.0) / 2.0;
        let key = |me: &mut App, area: R, label: &str, font: F, button: &str, radius: f32| {
            let act = Act::Cmd(vec!["press".into(), button.into()]);
            let pressed = on && me.down.as_ref() == Some(&act);
            let bg = if !on { t.panel } else if pressed { t.accent } else if me.hover(area) { t.hover } else { t.raised };
            me.g.fill(area, radius, bg);
            if !on {
                me.g.frame(area.inset(0.5), radius, 1.0, t.line);
            }
            me.g.text(label, font, area, if pressed { t.on_accent } else if on { t.text } else { t.dim }, 1);
            me.focus_ring(area, radius, &act);
            if on {
                me.hit(area, act);
            }
        };
        let cell = |x0: f32, c: i32, l: i32| r(x0 + c as f32 * 44.0, y + l as f32 * 44.0, 40.0, 40.0);
        let left = a.x + 16.0;
        let right = a.right() - 16.0 - 128.0;
        for (c, l, i, b) in [(1, 0, "\u{E70E}", "UP"), (0, 1, "\u{E76B}", "LEFT"), (2, 1, "\u{E76C}", "RIGHT"), (1, 2, "\u{E70D}", "DOWN")] {
            key(self, cell(left, c, l), i, F::IconSmall, b, 8.0);
        }
        for (c, l, b) in [(1, 0, "X"), (0, 1, "Y"), (2, 1, "A"), (1, 2, "B")] {
            key(self, cell(right, c, l), b, F::Strong, b, 20.0);
        }
        // Middle buttons: two columns
        let mid = (left + 128.0 + right) / 2.0;
        let bw = ((right - left - 128.0 - 44.0) / 2.0).clamp(40.0, 72.0);
        for (row, (l, lb, rr, rb)) in [("ZL", "ZL", "ZR", "ZR"), ("L", "L", "R", "R"), ("−", "MINUS", "+", "PLUS")].into_iter().enumerate() {
            let yy = y + 2.0 + row as f32 * 44.0;
            key(self, r(mid - bw - 3.0, yy, bw, 36.0), l, F::Strong, lb, 8.0);
            key(self, r(mid + 3.0, yy, bw, 36.0), rr, F::Strong, rb, 8.0);
        }
    }

    fn side(&mut self, s: &Shared, a: R) {
        let t = self.t;
        self.g.fill(a, 10.0, t.panel);
        // Each tab gets the width its label needs plus an equal share of what is left; if they do not fit, smaller text
        let labels = [tr("Activity"), tr("Apps"), tr("Files"), tr("Log")];
        let measure = |f: F| labels.map(|l| self.g.width(l, f));
        let mut widths = measure(F::Strong);
        let small = widths.iter().sum::<f32>() + 40.0 > a.w - 16.0;
        if small {
            widths = measure(F::Small);
        }
        let extra = (a.w - 16.0 - widths.iter().sum::<f32>()) / 4.0;
        let mut tx = a.x + 8.0;
        for (i, label) in labels.into_iter().enumerate() {
            let tw = widths[i] + extra;
            let b = r(tx, a.y + 6.0, tw, 34.0);
            tx += tw;
            let on = self.tab == i;
            if !on && self.hover(b) {
                self.g.fill(b.inset(2.0), 6.0, t.raised);
            }
            self.g.text(label, if small { F::Small } else if on { F::Strong } else { F::Body }, b, if on { t.text } else { t.dim }, 1);
            if on {
                self.g.fill(r(b.x + 8.0, b.bottom() - 1.0, b.w - 16.0, 2.5), 1.2, t.accent);
            }
            self.focus_ring(b.inset(3.0), 5.0, &Act::Tab(i));
            self.hit(b, Act::Tab(i));
        }
        let mut top = a.y + 48.0;
        if self.tab == 0 {
            top += self.now_card(s, r(a.x + 10.0, top, a.w - 20.0, 0.0)) + 6.0;
        }
        let options = r(a.x + 10.0, top, a.w - 20.0, 30.0);
        if self.tab == 1 {
            self.options_bar(options);
            top += 36.0;
        }
        if self.tab == 2 {
            top += self.path_bar(s, r(a.x + 10.0, top, a.w - 20.0, 32.0)) + 6.0;
        }
        self.list = r(a.x + 4.0, top, a.w - 8.0, a.bottom() - top - 6.0);
        let l = self.list;
        self.g.clip(l);
        let first = self.hits.len();
        let y0 = l.y - self.scroll[self.tab];
        let end = match self.tab {
            0 => self.events_list(s, r(l.x + 8.0, y0, l.w - 20.0, 0.0)),
            1 => self.titles_list(s, r(l.x + 6.0, y0, l.w - 18.0, 0.0)),
            2 => self.files_list(s, r(l.x + 6.0, y0, l.w - 18.0, 0.0)),
            LOG_TAB => self.log_list(s, r(l.x + 8.0, y0, l.w - 22.0, 0.0)),
            _ => self.lang_list(r(l.x + 6.0, y0, l.w - 18.0, 0.0)),
        };
        self.g.unclip();
        // What falls outside the list cannot be clicked
        for h in &mut self.hits[first..] {
            h.area = h.area.cut(&l);
        }
        let total = end - y0;
        self.scroll_max = (total - l.h).max(0.0);
        if self.scroll[self.tab] > self.scroll_max {
            self.scroll[self.tab] = self.scroll_max;
            unsafe { let _ = InvalidateRect(self.hwnd, None, false); }
        }
        if self.scroll_max > 0.0 {
            let th = (l.h * l.h / total).max(28.0);
            let bar = r(l.right() - 8.0, l.y + (l.h - th) * self.scroll[self.tab] / self.scroll_max, 5.0, th);
            let hot = self.drag.is_some() || self.hover(r(l.right() - 12.0, l.y, 12.0, l.h));
            self.g.fill(bar, 2.5, if hot { t.dim } else { t.hover });
            self.hits.push(Hit { area: r(l.right() - 12.0, l.y, 12.0, l.h), act: Act::Scroll });
        }
        if self.tab == 1 {
            self.options_menu();
        }
    }

    /// "Sort by" and "Group by"
    fn options_bar(&mut self, a: R) {
        let t = self.t;
        let w = (a.w - 6.0) / 2.0;
        for (i, label) in [(SORT, tr("Sort by")), (GROUP, tr("Group by"))] {
            let b = r(a.x + i as f32 * (w + 6.0), a.y, w, a.h);
            let act = Act::Menu(i);
            let open = self.menu == Some(i);
            let c = if self.by_type[i] { t.accent } else { t.text };
            self.g.fill(b, 7.0, if open || self.hover(b) { t.hover } else { t.raised });
            self.g.text(label, F::Small, r(b.x + 10.0, b.y, b.w - 34.0, b.h), c, 0);
            self.g.text(if open { "\u{E70E}" } else { "\u{E70D}" }, F::IconSmall, r(b.right() - 24.0, b.y, 16.0, b.h), t.dim, 0);
            self.focus_ring(b, 7.0, &act);
            self.hit(b, act);
            if open {
                self.menu_area = r(b.x, b.bottom() + 4.0, b.w, 76.0);
            }
        }
    }

    /// The open list of options, over the apps
    fn options_menu(&mut self) {
        let Some(i) = self.menu else { return };
        let t = self.t;
        let m = self.menu_area;
        self.g.fill(m, 8.0, t.raised);
        self.g.frame(m.inset(0.5), 8.0, 1.0, t.dim);
        let first = if i == SORT { tr("Name") } else { tr("(None)") };
        for (n, (label, by_type)) in [(first, false), (tr("Type"), true)].into_iter().enumerate() {
            let row = r(m.x + 4.0, m.y + 4.0 + n as f32 * 34.0, m.w - 8.0, 34.0);
            let act = Act::Pick(i, by_type);
            if row.has(self.mouse.0, self.mouse.1) {
                self.g.fill(row, 6.0, t.hover);
            }
            self.g.text(label, F::Body, r(row.x + 10.0, row.y, row.w - 36.0, row.h), t.text, 0);
            if self.by_type[i] == by_type {
                self.g.text("\u{E73E}", F::IconSmall, r(row.right() - 24.0, row.y, 16.0, row.h), t.accent, 0);
            }
            self.focus_ring(row.inset(2.0), 5.0, &act);
            self.hit(row, act);
        }
    }

    /// What is happening right now
    fn now_card(&mut self, s: &Shared, a: R) -> f32 {
        let t = self.t;
        let now = store::epoch_ms();
        let note = self.events.iter().rev().find(|e| e.state == "note" && now.saturating_sub(e.ms) < 600_000).map(|e| (e.who.clone(), e.text.clone()));
        let (head, body, col) = match self.running() {
            Some(e) => {
                // A plugin that is already new asks somebody at the console
                let ask = e.cmd.starts_with("update") && s.link == Link::Online;
                let what = if ask { tr("Accept it on the console: hold L, R and + on the GamePad. You have one minute.").into() } else { describe(&e.cmd, s) };
                (trf("{0} · running, {1} s", &[&who_name(&e.who), &(now.saturating_sub(e.ms) / 1000)]), what, t.accent)
            }
            None => match note {
                Some((who, text)) => (who_name(&who).to_string(), text, t.accent),
                None => (tr("Idle").into(), tr("Everything done to your console shows up here.").into(), t.dim),
            },
        };
        let h = self.g.para(&body, F::Strong, 0.0, 0.0, a.w - 28.0, None, false).min(96.0);
        let card = r(a.x, a.y, a.w, h + 38.0);
        self.g.fill(card, 8.0, t.raised);
        self.g.text(&head, F::Small, r(a.x + 14.0, a.y + 8.0, a.w - 28.0, 18.0), col, 0);
        self.g.clip(card.inset(4.0));
        self.g.para(&body, F::Strong, a.x + 14.0, a.y + 27.0, a.w - 28.0, Some(t.text), false);
        self.g.unclip();
        card.h
    }

    fn events_list(&mut self, s: &Shared, a: R) -> f32 {
        let t = self.t;
        let mut y = a.y;
        let now = store::epoch_ms();
        for i in (0..self.events.len()).rev() {
            let e = &self.events[i];
            let lost = e.state == "start" && now.saturating_sub(e.ms) >= 180_000;
            let (icon, col) = match e.state.as_str() {
                "ok" => ("\u{E73E}", t.ok),
                "error" => ("\u{E711}", t.err),
                "note" => ("\u{E8BD}", t.accent),
                _ if lost => ("\u{E7BA}", t.warn),
                _ => ("\u{E712}", t.accent),
            };
            let tx = a.x + 24.0;
            let tw = a.w - 24.0;
            let title = if e.state == "note" { e.text.clone() } else { describe(&e.cmd, s) };
            let sub = match e.state.as_str() {
                "note" => format!("{}  ·  {}", e.at, who_name(&e.who)),
                "start" if lost => format!("{}  ·  {}  ·  {}", e.at, who_name(&e.who), tr("interrupted")),
                "start" => format!("{}  ·  {}  ·  {}", e.at, who_name(&e.who), tr("running")),
                _ => format!("{}  ·  {}  ·  {:.1} s", e.at, who_name(&e.who), e.secs),
            };
            let (err, file) = (if e.state == "error" { message(&e.text) } else { String::new() }, e.file.clone());
            // Out of view, measuring is enough
            let h1 = self.g.para(&title, F::Body, tx, y + 7.0, tw, None, false);
            let h2 = if err.is_empty() { 0.0 } else { self.g.para(&err, F::Small, tx, 0.0, tw, None, false) + 2.0 };
            let h = 7.0 + h1 + h2 + 18.0 + 7.0;
            if y + h > self.list.y && y < self.list.bottom() {
                if !file.is_empty() {
                    let row = r(a.x - 4.0, y + 1.0, a.w + 6.0, h - 2.0);
                    if self.hover(row.cut(&self.list)) {
                        self.g.fill(row, 6.0, t.raised);
                    }
                    let act = Act::Open(file);
                    self.focus_ring(row.inset(2.0), 4.0, &act);
                    self.hit(row, act);
                }
                self.g.text(icon, F::IconSmall, r(a.x, y + 7.0, 18.0, 18.0), col, 0);
                self.g.para(&title, F::Body, tx, y + 7.0, tw, Some(t.text), false);
                if h2 > 0.0 {
                    self.g.para(&err, F::Small, tx, y + 7.0 + h1, tw, Some(t.err), false);
                }
                self.g.text(&sub, F::Small, r(tx, y + 7.0 + h1 + h2, tw, 18.0), t.dim, 0);
            }
            y += h;
        }
        if self.events.is_empty() {
            y += 12.0;
            y += self.g.para(tr("No activity yet."), F::Body, a.x, y, a.w, Some(t.dim), true);
        }
        y
    }

    fn titles_list(&mut self, s: &Shared, a: R) -> f32 {
        let t = self.t;
        let mut y = a.y;
        if s.titles.is_empty() {
            return y + 12.0 + self.g.para(tr("The list will appear when the console connects."), F::Body, a.x + 8.0, y + 12.0, a.w - 16.0, Some(t.dim), true);
        }
        let current = s.status["title_id"].as_str().unwrap_or("").to_string();
        let online = s.link == Link::Online;
        let group = self.by_type[GROUP];
        let order = app_order(s.titles.iter().map(|x| app_type(&x.on, online && x.id == current)), group || self.by_type[SORT]);
        let mut last = None;
        for &(i, kind) in &order {
            let x = &s.titles[i];
            if group && last != Some(kind) {
                last = Some(kind);
                let name = match kind {
                    0 => tr("Open now"),
                    1 => tr("USB drive"),
                    2 => tr("Game disc"),
                    3 => tr("Console storage"),
                    _ => x.on.as_str(),
                };
                let n = order.iter().filter(|o| o.1 == kind).count();
                let head = r(a.x, y + 1.0, a.w, 28.0);
                let act = Act::Fold(kind);
                if self.hover(head.cut(&self.list)) {
                    self.g.fill(head, 6.0, t.raised);
                }
                self.g.text(if self.folded[kind] { "\u{E76C}" } else { "\u{E70D}" }, F::IconSmall, r(a.x + 10.0, head.y, 16.0, head.h), t.dim, 0);
                self.g.text(&format!("{name} ({n})"), F::Small, r(a.x + 32.0, head.y, a.w - 42.0, head.h), t.accent, 0);
                self.focus_ring(head.inset(2.0), 5.0, &act);
                self.hit(head, act);
                y += 32.0;
            }
            if group && self.folded[kind] {
                continue;
            }
            let row = r(a.x, y, a.w, 48.0);
            y += 50.0;
            if row.bottom() < self.list.y || row.y > self.list.bottom() {
                continue;
            }
            let act = Act::Risky(vec!["launch".into(), x.id.clone()]);
            let open = x.id == current && online;
            let on = online && !protected(&x.id) && !open;
            let ask = self.asking(&act);
            if ask || (on && self.hover(row.cut(&self.list))) {
                self.g.fill(row, 7.0, if ask { t.hover } else { t.raised });
            }
            let on_text = match x.on.as_str() {
                "mlc" => tr("Console storage"),
                "usb" => tr("USB drive"),
                "odd" => tr("Game disc"),
                o => o,
            };
            let (sub, col) = if ask {
                (tr("Press again to open"), t.warn)
            } else if open {
                (tr("Open now"), t.ok)
            } else if protected(&x.id) {
                (tr("Protected: open it from the console"), t.dim)
            } else {
                (on_text, t.dim)
            };
            self.g.text(&x.name, F::Strong, r(row.x + 10.0, row.y + 6.0, row.w - 20.0, 19.0), if on || open { t.text } else { t.dim }, 0);
            self.g.text(sub, F::Small, r(row.x + 10.0, row.y + 25.0, row.w - 20.0, 17.0), col, 0);
            self.focus_ring(row.inset(2.0), 5.0, &act);
            if on {
                self.hit(row, act);
            }
        }
        y
    }

    fn path_bar(&mut self, s: &Shared, a: R) -> f32 {
        let t = self.t;
        let up = s.dir.rfind('/').map(|i| if i == 0 { "/".to_string() } else { s.dir[..i].to_string() });
        let on = s.dir != "/";
        let b = r(a.x, a.y, 34.0, 32.0);
        self.button(b, "", "\u{E74A}", Act::Dir(up.unwrap_or("/".into())), on, false);
        // If it does not fit, the end of the path is what matters
        let shown = if on { s.dir[1..].replace('/', " › ") } else { tr("Console drives").into() };
        let max = ((a.w - 46.0) / 7.2) as usize;
        let n = shown.chars().count();
        let shown = if n > max { format!("…{}", shown.chars().skip(n - max).collect::<String>()) } else { shown };
        self.g.text(&shown, F::Strong, r(a.x + 44.0, a.y, a.w - 44.0, 32.0), t.text, 0);
        a.h
    }

    fn files_list(&mut self, s: &Shared, a: R) -> f32 {
        let t = self.t;
        let mut y = a.y;
        let msg = match &s.entries {
            _ if s.link != Link::Online && s.entries.is_none() => tr("The folders will appear when the console connects.").to_string(),
            None => tr("Opening…").into(),
            Some(Err(e)) => trf("Could not open: {0}", &[&message(e)]),
            Some(Ok(v)) if v.is_empty() => tr("This folder is empty.").into(),
            Some(Ok(_)) => String::new(),
        };
        if !msg.is_empty() {
            let c = if matches!(s.entries, Some(Err(_))) { t.err } else { t.dim };
            return y + 12.0 + self.g.para(&msg, F::Body, a.x + 8.0, y + 12.0, a.w - 16.0, Some(c), true);
        }
        let Some(Ok(v)) = &s.entries else { return y };
        for e in v {
            let row = r(a.x, y, a.w, 46.0);
            y += 47.0;
            if row.bottom() < self.list.y || row.y > self.list.bottom() {
                continue;
            }
            let path = format!("{}/{}", s.dir.trim_end_matches('/'), e.name);
            let act = if e.dir { Act::Dir(path.clone()) } else { Act::Risky(vec!["get".into(), path.clone()]) };
            let ask = self.asking(&act);
            if ask || self.hover(row.cut(&self.list)) {
                self.g.fill(row, 7.0, if ask { t.hover } else { t.raised });
            }
            let note = about(&path, s);
            let (sub, col) = if ask {
                (tr("Press again to copy it to the PC").to_string(), t.warn)
            } else if e.dir {
                (note.unwrap_or(tr("Folder").into()), t.dim)
            } else {
                (crate::ops::human(e.size), t.dim)
            };
            self.g.text(if e.dir { "\u{E8B7}" } else { "\u{E7C3}" }, F::Icon, r(row.x + 8.0, row.y, 22.0, row.h), if e.dir { t.accent } else { t.dim }, 0);
            self.g.text(&e.name, F::Strong, r(row.x + 36.0, row.y + 5.0, row.w - 42.0, 19.0), t.text, 0);
            self.g.text(&sub, F::Small, r(row.x + 36.0, row.y + 24.0, row.w - 42.0, 17.0), col, 0);
            self.focus_ring(row.inset(2.0), 5.0, &act);
            self.hit(row, act);
        }
        y
    }

    fn lang_list(&mut self, a: R) -> f32 {
        let t = self.t;
        let mut y = a.y;
        self.g.text(tr("Language"), F::Small, r(a.x + 10.0, y, a.w - 20.0, 22.0), t.dim, 0);
        y += 24.0;
        for i in std::iter::once(None).chain((0..LANGS.len()).map(Some)) {
            let row = r(a.x, y, a.w, 40.0);
            y += 42.0;
            let act = Act::Lang(i);
            if self.hover(row.cut(&self.list)) {
                self.g.fill(row, 7.0, t.raised);
            }
            self.g.text(i.map_or(tr("Same as the console"), |i| LANGS[i].name), F::Strong, r(row.x + 10.0, row.y, row.w - 44.0, row.h), t.text, 0);
            if self.picked == i {
                self.g.text("\u{E73E}", F::IconSmall, r(row.right() - 28.0, row.y, 18.0, row.h), t.accent, 0);
            }
            self.focus_ring(row.inset(2.0), 5.0, &act);
            self.hit(row, act);
        }
        y
    }

    /// The log of the console is technical and always in English
    fn log_list(&mut self, s: &Shared, a: R) -> f32 {
        let t = self.t;
        let mut y = a.y + 4.0;
        if s.log.is_empty() {
            return y + 8.0 + self.g.para(tr("The console log will appear once it connects."), F::Body, a.x, y + 8.0, a.w, Some(t.dim), true);
        }
        for l in &s.log {
            // "2026-12-25 22:49:39.107 text" -> time and text
            let (time, msg) = match (l.get(11..19), l.get(24..)) {
                (Some(h), Some(m)) if l.as_bytes().get(4) == Some(&b'-') => (h, m),
                _ => ("", l.as_str()),
            };
            let c = if msg.contains("ERROR") || msg.contains("connection closed") || msg.contains("rejected") { t.err } else { t.text };
            let h = self.g.para(msg, F::Mono, 0.0, 0.0, a.w - 62.0, None, false);
            if y + h > self.list.y && y < self.list.bottom() {
                self.g.para(time, F::Mono, a.x, y, 60.0, Some(t.dim), false);
                self.g.para(msg, F::Mono, a.x + 62.0, y, a.w - 62.0, Some(c), false);
            }
            y += h + 4.0;
        }
        y
    }

    fn paint(&mut self, dc: HDC) {
        let mut rc = RECT::default();
        unsafe { let _ = GetClientRect(self.hwnd, &mut rc); }
        if rc.right <= 0 || rc.bottom <= 0 {
            return;
        }
        // Fonts depend on the language
        if self.lang != i18n::current() {
            self.lang = i18n::current();
            if let Ok(g) = Gfx::new() {
                self.g = g;
            }
        }
        // The content needs 780x556: it always fits in an 800x600 pixel window, even if Windows uses a larger scale
        let dpi = unsafe { GetDpiForWindow(self.hwnd) } as f32 / 96.0;
        self.scale = dpi.min(rc.right as f32 / 780.0).min(rc.bottom as f32 / 556.0).max(0.5);
        let (w, h) = (rc.right as f32 / self.scale, rc.bottom as f32 / self.scale);
        let state = self.state.clone();
        let s = state.lock().unwrap();
        self.hits.clear();
        if self.g.begin(dc, rc.right, rc.bottom, self.scale, self.t.bg).is_err() {
            return;
        }
        self.header(&s, w);
        let side = (w * 0.36).clamp(286.0, 440.0);
        let left = w - side - 48.0;
        let body = h - 64.0 - 16.0;
        let view = body - 156.0;
        self.viewer(&s, r(16.0, 64.0, left, view));
        self.pad(&s, r(16.0, 64.0 + view + 10.0, left, 146.0));
        self.side(&s, r(w - side - 16.0, 64.0, side, body));
        drop(s);
        if self.g.end().is_err() {
            // Surface lost: create another one and repaint
            if let Ok(g) = Gfx::new() {
                self.g = g;
                self.redraw();
            }
        }
    }

    // ---- Input ----
    fn redraw(&self) {
        unsafe { let _ = InvalidateRect(self.hwnd, None, false); }
    }

    fn at(&self, x: f32, y: f32) -> Option<Act> {
        self.hits.iter().rev().find(|h| h.area.has(x, y)).map(|h| h.act.clone())
    }

    fn activate(&mut self, act: Act, pos: Option<(f32, f32)>) {
        if !matches!(act, Act::Risky(_)) {
            self.confirm = None;
        }
        if !matches!(act, Act::Menu(_)) {
            self.menu = None;
        }
        match act {
            Act::Menu(i) => self.menu = if self.menu == Some(i) { None } else { Some(i) },
            Act::Fold(kind) => {
                self.folded[kind] = !self.folded[kind];
                let _ = store::set(FOLD_KEY, save_folded(&self.folded));
            }
            Act::Pick(i, by_type) => {
                self.by_type[i] = by_type;
                self.scroll[1] = 0.0;
                if self.focus.is_some() {
                    self.focus = Some(Act::Menu(i));
                }
                let _ = store::set(VIEW_KEYS[i], if by_type { "type".into() } else { Value::Null });
            }
            Act::Screen(pad) => {
                self.state.lock().unwrap().gamepad = pad;
                let _ = self.tx.send(vec![]);
            }
            Act::Live => {
                let mut s = self.state.lock().unwrap();
                s.live = !s.live;
            }
            Act::Lang(i) => {
                if let Ok(c) = store::set("language", i.map_or(Value::Null, |i| LANGS[i].code.into())) {
                    i18n::apply(&c);
                    self.picked = i;
                }
            }
            Act::Tab(i) => {
                self.tab = i;
                self.state.lock().unwrap().want_log = i == LOG_TAB;
                let _ = self.tx.send(vec![]);
                let s = self.state.lock().unwrap();
                let load = i == 2 && !matches!(s.entries, Some(Ok(_)));
                let dir = s.dir.clone();
                drop(s);
                if load {
                    self.go(dir);
                }
            }
            Act::Cmd(c) => {
                let _ = self.tx.send(c);
            }
            Act::Risky(ref c) => {
                if self.asking(&act) {
                    let _ = self.tx.send(c.clone());
                    self.confirm = None;
                } else {
                    self.confirm = Some((act, Instant::now()));
                }
            }
            Act::Image => {
                if let Some((x, y)) = pos {
                    let i = self.image;
                    let px = ((x - i.x) / i.w * 1280.0).clamp(0.0, 1279.0) as i32;
                    let py = ((y - i.y) / i.h * 720.0).clamp(0.0, 719.0) as i32;
                    let _ = self.tx.send(cmd(&format!("touch {px} {py}")));
                }
            }
            Act::Open(f) => self.open(&f),
            Act::Dir(d) => self.go(d),
            Act::Folder => {
                let d = store::root().join("captures");
                let _ = std::fs::create_dir_all(&d);
                self.open(&d.display().to_string());
            }
            Act::Scroll => {}
        }
        self.redraw();
    }

    fn go(&mut self, dir: String) {
        let mut s = self.state.lock().unwrap();
        s.dir = dir.clone();
        s.entries = None;
        drop(s);
        self.scroll[2] = 0.0;
        self.focus = None;
        let _ = self.tx.send(vec!["@ls".into(), dir]);
    }

    fn open(&self, path: &str) {
        // Folders and images only: the activity is read from a file
        let p = std::path::Path::new(path);
        if p.is_dir() || (p.is_file() && p.extension().map_or(false, |e| e.eq_ignore_ascii_case("jpg"))) {
            unsafe { ShellExecuteW(self.hwnd, w!("open"), &HSTRING::from(path), PCWSTR::null(), PCWSTR::null(), SW_SHOWNORMAL) };
        } else if p.is_file() {
            // Files copied from the console are never run or opened: they are only shown in their folder
            unsafe { ShellExecuteW(self.hwnd, w!("open"), w!("explorer.exe"), &HSTRING::from(format!("/select,\"{path}\"")), PCWSTR::null(), SW_SHOWNORMAL) };
        }
    }

    fn scroll_by(&mut self, d: f32) {
        self.menu = None;
        self.scroll[self.tab] = (self.scroll[self.tab] + d).clamp(0.0, self.scroll_max);
        self.redraw();
    }

    fn key(&mut self, k: u16) -> bool {
        match VIRTUAL_KEY(k) {
            // With a list of options open, Tab and the arrows only move through it
            VK_TAB | VK_UP | VK_DOWN if k == VK_TAB.0 || self.menu.is_some() => {
                let menu = self.menu.is_some();
                let v: Vec<Act> = self.hits.iter().filter(|h| !menu || matches!(h.act, Act::Pick(..))).filter(|h| h.act != Act::Scroll && h.act != Act::Image && h.area.h > 0.0).map(|h| h.act.clone()).collect();
                if v.is_empty() {
                    return true;
                }
                let back = k == VK_UP.0 || k == VK_TAB.0 && unsafe { GetKeyState(VK_SHIFT.0 as i32) } < 0;
                let i = self.focus.as_ref().and_then(|f| v.iter().position(|a| a == f));
                self.focus = Some(v[match (i, back) {
                    (None, false) => 0,
                    (None, true) => v.len() - 1,
                    (Some(i), false) => (i + 1) % v.len(),
                    (Some(i), true) => (i + v.len() - 1) % v.len(),
                }].clone());
            }
            VK_RETURN | VK_SPACE => {
                if let Some(f) = self.focus.clone().filter(|f| self.hits.iter().any(|h| h.act == *f)) {
                    self.activate(f, None);
                }
            }
            VK_ESCAPE => {
                if let Some(i) = self.menu.take() {
                    self.focus = self.focus.is_some().then_some(Act::Menu(i));
                    self.redraw();
                    return true;
                }
                self.focus = None;
                self.confirm = None;
            }
            VK_NEXT => self.scroll_by(self.list.h * 0.9),
            VK_PRIOR => self.scroll_by(-self.list.h * 0.9),
            VK_DOWN => self.scroll_by(40.0),
            VK_UP => self.scroll_by(-40.0),
            _ => return false,
        }
        self.redraw();
        true
    }

    fn drag_to(&mut self, y: f32) {
        if let Some(start) = self.drag {
            let l = self.list;
            let th = (l.h * l.h / (self.scroll_max + l.h)).max(28.0);
            self.drag = Some(y);
            self.scroll_by((y - start) * self.scroll_max / (l.h - th).max(1.0));
        }
    }

    fn style(&mut self) {
        self.t = theme();
        let bgr = |c: u32| COLORREF((c & 255) << 16 | c & 0xFF00 | c >> 16);
        unsafe {
            let dark = BOOL(self.t.dark as i32);
            let _ = DwmSetWindowAttribute(self.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark as *const _ as *const _, 4);
            // Windows 10 does not allow these colors: it keeps its own dark or light title bar
            for (k, c) in [(DWMWA_CAPTION_COLOR, self.t.bg), (DWMWA_TEXT_COLOR, self.t.text), (DWMWA_BORDER_COLOR, self.t.line)] {
                let _ = DwmSetWindowAttribute(self.hwnd, k, &bgr(c) as *const _ as *const _, 4);
            }
        }
        self.redraw();
    }

    fn tick(&mut self) {
        self.ticks += 1;
        let news = self.read_activity();
        let expired = self.confirm.as_ref().map_or(false, |c| c.1.elapsed() >= Duration::from_secs(4));
        if expired {
            self.confirm = None;
        }
        if news || expired || self.ticks % 5 == 0 && (self.running().is_some() || self.state.lock().unwrap().link != Link::Online) || self.ticks % 100 == 0 {
            self.redraw();
        }
    }
}

extern "system" fn wndproc(hwnd: HWND, msg: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    unsafe {
        let p = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as *mut App;
        let Some(app) = p.as_mut() else { return DefWindowProcW(hwnd, msg, wp, lp) };
        let pos = |a: &App| ((lp.0 as i16) as f32 / a.scale, ((lp.0 >> 16) as i16) as f32 / a.scale);
        match msg {
            WM_PAINT => {
                let mut ps = PAINTSTRUCT::default();
                let dc = BeginPaint(hwnd, &mut ps);
                app.paint(dc);
                let _ = EndPaint(hwnd, &ps);
            }
            WM_PRINTCLIENT => app.paint(HDC(wp.0 as *mut _)),
            WM_ERASEBKGND => return LRESULT(1),
            WM_GETMINMAXINFO => (*(lp.0 as *mut MINMAXINFO)).ptMinTrackSize = POINT { x: 800, y: 600 },
            WM_SIZE => {
                app.state.lock().unwrap().visible = wp.0 as u32 != SIZE_MINIMIZED;
                app.redraw();
            }
            WM_DPICHANGED => {
                let q = *(lp.0 as *const RECT);
                let _ = SetWindowPos(hwnd, None, q.left, q.top, q.right - q.left, q.bottom - q.top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            WM_SETTINGCHANGE => app.style(),
            WM_APP => app.redraw(),
            WM_TIMER => app.tick(),
            WM_MOUSEMOVE => {
                let was = app.at(app.mouse.0, app.mouse.1);
                app.mouse = pos(app);
                app.drag_to(app.mouse.1);
                if was != app.at(app.mouse.0, app.mouse.1) {
                    app.redraw();
                }
                let _ = TrackMouseEvent(&mut TRACKMOUSEEVENT { cbSize: std::mem::size_of::<TRACKMOUSEEVENT>() as u32, dwFlags: TME_LEAVE, hwndTrack: hwnd, dwHoverTime: 0 });
            }
            WM_MOUSELEAVE => {
                app.mouse = (-1.0, -1.0);
                app.redraw();
            }
            WM_LBUTTONDOWN => {
                app.mouse = pos(app);
                app.focus = None;
                app.down = app.at(app.mouse.0, app.mouse.1);
                // As in Windows, a click outside the list of options only closes it
                if app.menu.is_some() && !matches!(app.down, Some(Act::Menu(_) | Act::Pick(..))) {
                    app.menu = None;
                    app.down = None;
                }
                if app.down == Some(Act::Scroll) {
                    app.drag = Some(app.mouse.1);
                }
                SetCapture(hwnd);
                app.redraw();
            }
            WM_LBUTTONUP => {
                let _ = ReleaseCapture();
                app.mouse = pos(app);
                app.drag = None;
                let up = app.at(app.mouse.0, app.mouse.1);
                if let Some(a) = app.down.take().filter(|a| up.as_ref() == Some(a)) {
                    app.activate(a, Some(app.mouse));
                }
                app.redraw();
            }
            WM_CAPTURECHANGED => {
                if lp.0 != hwnd.0 as isize {
                    app.drag = None;
                }
            }
            WM_MOUSEWHEEL => app.scroll_by(-((wp.0 >> 16) as i16 as f32) / 120.0 * 60.0),
            WM_SETCURSOR if lp.0 as u16 as u32 == HTCLIENT => {
                let hand = app.at(app.mouse.0, app.mouse.1).map_or(false, |a| a != Act::Scroll);
                SetCursor(LoadCursorW(None, if hand { IDC_HAND } else { IDC_ARROW }).unwrap_or_default());
                return LRESULT(1);
            }
            WM_KEYDOWN if app.key(wp.0 as u16) => {}
            WM_DESTROY => {
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                PostQuitMessage(0);
            }
            _ => return DefWindowProcW(hwnd, msg, wp, lp),
        }
        LRESULT(0)
    }
}

fn fatal(e: impl std::fmt::Display) -> ! {
    unsafe { MessageBoxW(None, &HSTRING::from(format!("{}\n{e}", tr("Could not open the window."))), w!("CafeDeckPilot"), MB_ICONERROR) };
    std::process::exit(1)
}

pub fn run() {
    unsafe {
        let _ = SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        let _ = SetCurrentProcessExplicitAppUserModelID(w!("HaiScS.CafeDeckPilot"));
        let config = store::load().unwrap_or(Value::Null);
        i18n::apply(&config);
        let class = w!("CafeDeckPilot");
        // One window only: if it is already open, bring it to the front
        if let Ok(h) = FindWindowW(class, None) {
            if IsIconic(h).as_bool() {
                let _ = ShowWindow(h, SW_RESTORE);
            }
            let _ = SetForegroundWindow(h);
            return;
        }
        let inst: HINSTANCE = GetModuleHandleW(None).unwrap().into();
        let icon = LoadIconW(inst, PCWSTR(1 as *const u16)).unwrap_or_default();
        RegisterClassExW(&WNDCLASSEXW {
            cbSize: std::mem::size_of::<WNDCLASSEXW>() as u32,
            lpfnWndProc: Some(wndproc),
            hInstance: inst,
            hIcon: icon,
            hIconSm: icon,
            lpszClassName: class,
            ..Default::default()
        });
        let hwnd = CreateWindowExW(WINDOW_EX_STYLE(0), class, class, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1100, 740, None, None, inst, None).unwrap_or_else(|e| fatal(e));
        let state: State = Arc::new(Mutex::new(Shared {
            gamepad: true, live: true, visible: true, want_log: false, pause_until: None, dir: "/".into(), entries: None, link: Link::Searching, host: String::new(), status: Value::Null,
            frame: None, frame_no: 0, frame_error: String::new(), titles: vec![], log: vec![],
        }));
        let (tx, rx) = std::sync::mpsc::channel();
        let mut app = Box::new(App {
            hwnd, g: Gfx::new().unwrap_or_else(|e| fatal(e)), t: theme(), state: state.clone(), tx, scale: 1.0, hits: vec![], mouse: (-1.0, -1.0), down: None, focus: None,
            confirm: None, tab: 0, scroll: [0.0; 5], scroll_max: 0.0, list: R::default(), image: R::default(), drag: None, events: vec![], tail: 0, ticks: 0, lang: i18n::current(), picked: config["language"].as_str().and_then(i18n::index),
            by_type: VIEW_KEYS.map(|k| config[k] == "type"), folded: read_folded(&config[FOLD_KEY]), menu: None, menu_area: R::default(),
        });
        app.read_activity();
        app.style();
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, &mut *app as *mut App as isize);
        let k = GetDpiForWindow(hwnd) as f32 / 96.0;
        let _ = SetWindowPos(hwnd, None, 0, 0, (1100.0 * k) as i32, (740.0 * k) as i32, SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
        let _ = ShowWindow(hwnd, SW_SHOWNORMAL);
        SetTimer(hwnd, 1, 200, None);
        let id = hwnd.0 as isize;
        std::thread::spawn(move || worker::run(state, rx, id));
        let mut m = MSG::default();
        while GetMessageW(&mut m, None, 0, 0).as_bool() {
            let _ = TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
}

/// What the console is doing some milliseconds after an order that takes the connection away
fn after(order: &str, ms: u64, old: bool) -> Option<&'static str> {
    // An older plugin still answers for a moment. Later, it means that the console is already back
    if old && ms > 12_000 {
        return None;
    }
    match order.split(' ').next()? {
        "reboot" if ms < 75_000 => Some(tr("Restarting the console…")),
        "launch" | "menu" if ms < 25_000 => Some(tr("Switching apps…")),
        "shutdown" => Some(tr("Console turned off")),
        _ => None,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn apps_are_ordered_by_type_and_keep_their_names_in_order() {
        // Already sorted by name; the third one is open
        let types = || ["mlc", "usb", "usb", "odd", "mlc", "?"].iter().enumerate().map(|(i, on)| app_type(on, i == 2));
        let order = |by_type| app_order(types(), by_type).iter().map(|x| x.0).collect::<Vec<_>>();
        assert_eq!(order(false), [0, 1, 2, 3, 4, 5]);
        assert_eq!(order(true), [2, 1, 3, 0, 4, 5]);
    }

    #[test]
    fn the_last_order_never_hides_that_the_plugin_is_old() {
        for order in ["shutdown", "reboot", "menu", "launch 0005000010101d00"] {
            assert!(after(order, 2_000, true).is_some() && after(order, 2_000, false).is_some());
            assert_eq!(after(order, 13_000, true), None);
        }
        assert!(after("shutdown", u64::MAX, false).is_some());
        assert_eq!(after("reboot", 75_000, false), None);
    }

    #[test]
    fn closed_groups_are_remembered() {
        let f = [false, true, false, true, false];
        assert_eq!(save_folded(&f), serde_json::json!(["usb", "console"]));
        assert_eq!(read_folded(&save_folded(&f)), f);
        assert_eq!(save_folded(&[false; 5]), Value::Null);
        // Missing or damaged settings: everything open
        assert_eq!(read_folded(&Value::Null), [false; 5]);
        assert_eq!(read_folded(&serde_json::json!([1, "x"])), [false; 5]);
    }
}
