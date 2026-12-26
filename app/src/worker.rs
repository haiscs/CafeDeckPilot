//! Thread that talks to the console so the window never has to wait.
use crate::{bridge::BUSY, i18n, ops, store};
use serde_json::Value;
use std::{sync::{mpsc::{Receiver, RecvTimeoutError}, Arc, Mutex}, time::{Duration, Instant}};
use windows::Win32::Foundation::{HWND, LPARAM, WPARAM};
use windows::Win32::Graphics::Imaging::*;
use windows::Win32::System::Com::*;
use windows::Win32::UI::WindowsAndMessaging::{PostMessageW, WM_APP};

#[derive(Clone, Default)]
pub struct Frame {
    pub gamepad: bool,
    pub w: u32,
    pub h: u32,
    pub bgra: Arc<Vec<u8>>,
}

#[derive(Clone, PartialEq)]
pub enum Link {
    Searching,
    Online,
    /// The console answers, but with a plugin that does not encrypt: it has to be updated first
    Old,
    Offline(String),
}

pub struct Title {
    pub id: String,
    pub on: String,
    pub name: String,
}

pub struct Shared {
    // What the window asks for
    pub gamepad: bool,
    pub live: bool,
    pub visible: bool,
    pub want_log: bool,
    pub pause_until: Option<Instant>,
    /// Folder open in the Files tab
    pub dir: String,
    pub entries: Option<Result<Vec<ops::Entry>, String>>,
    // What is known about the console
    pub link: Link,
    pub host: String,
    pub status: Value,
    pub frame: Option<Frame>,
    pub frame_no: u64,
    pub frame_error: String,
    pub titles: Vec<Title>,
    pub log: Vec<String>,
}

pub type State = Arc<Mutex<Shared>>;

pub fn run(state: State, rx: Receiver<Vec<String>>, hwnd: isize) {
    unsafe {
        let _ = CoInitializeEx(None, COINIT_MULTITHREADED);
    }
    let changed = || unsafe {
        let _ = PostMessageW(HWND(hwnd as *mut _), WM_APP, WPARAM(0), LPARAM(0));
    };
    let (mut next_status, mut next_shot, mut next_log) = (Instant::now(), Instant::now(), Instant::now());
    let mut fails = 0;
    loop {
        match rx.recv_timeout(Duration::from_millis(120)) {
            // An empty list only asks to refresh now
            Ok(args) if args.first().map_or(false, |a| a == "@ls") => {
                let r = ops::connect(Duration::from_secs(60)).and_then(|mut b| ops::list(&mut b, &args[1]));
                let mut s = state.lock().unwrap();
                if s.dir == args[1] {
                    s.entries = Some(r);
                }
                drop(s);
                changed();
            }
            Ok(args) => {
                if !args.is_empty() {
                    let _ = ops::tracked("user", &args);
                    // The window reads the activity every 200 ms and decides whether to pause the image
                    std::thread::sleep(Duration::from_millis(300));
                    next_status = Instant::now();
                }
                next_shot = Instant::now();
                next_log = Instant::now();
            }
            Err(RecvTimeoutError::Timeout) => {}
            Err(RecvTimeoutError::Disconnected) => return,
        }
        let (gamepad, live, want_log, mut no_titles, has_frame) = {
            let s = state.lock().unwrap();
            if !s.visible {
                continue;
            }
            (s.gamepad, s.live, s.want_log, s.titles.is_empty(), s.frame.as_ref().map_or(false, |f| f.gamepad == s.gamepad))
        };
        let now = Instant::now();
        let (online, paused) = {
            let s = state.lock().unwrap();
            (s.link == Link::Online, s.pause_until.map_or(false, |t| now < t))
        };
        let status_due = now >= next_status;
        let shot_due = online && !paused && now >= next_shot && (live || !has_frame);
        let log_due = online && want_log && now >= next_log;
        if !status_due && !shot_due && !log_due {
            continue;
        }

        let host = store::load().ok().and_then(|c| c["host"].as_str().map(String::from)).unwrap_or_default();
        // Automatic queries give way: if a command is running, try again later
        let mut b = match ops::connect(Duration::ZERO) {
            Ok(b) if b.old() => {
                fails = 0;
                next_status = Instant::now() + Duration::from_secs(3);
                let mut s = state.lock().unwrap();
                s.link = Link::Old;
                s.host = host;
                drop(s);
                changed();
                continue;
            }
            Ok(b) => b,
            Err(e) if e == BUSY => continue,
            Err(e) => {
                fails += 1;
                next_status = Instant::now() + Duration::from_millis(1500);
                // A single failure is normal while switching apps
                if fails >= 2 || !online {
                    let mut s = state.lock().unwrap();
                    s.link = Link::Offline(e);
                    s.host = host;
                    drop(s);
                    changed();
                }
                continue;
            }
        };
        if status_due {
            match ops::call_json(&mut b, "status quiet", 8) {
                Ok(v) => {
                    fails = 0;
                    next_status = Instant::now() + Duration::from_secs(3);
                    // The window follows the console language, and remembers it for the next start
                    let lang = v["language"].as_str().filter(|l| i18n::index(l).is_some()).unwrap_or("");
                    let new_lang = !lang.is_empty() && store::load().map_or(false, |c| c["console_language"] != lang);
                    if new_lang {
                        if let Ok(c) = store::set("console_language", lang.into()) {
                            i18n::apply(&c);
                        }
                    }
                    let mut s = state.lock().unwrap();
                    if new_lang {
                        s.titles.clear(); // title names come in the console language
                        no_titles = true;
                    }
                    s.link = Link::Online;
                    s.host = host;
                    s.status = v;
                }
                Err(e) => {
                    fails += 1;
                    next_status = Instant::now() + Duration::from_millis(1500);
                    if fails >= 2 || !online {
                        state.lock().unwrap().link = Link::Offline(e);
                    }
                    changed();
                    continue;
                }
            }
            if no_titles {
                if let Ok(Value::Array(v)) = ops::call_json(&mut b, "titles", 60) {
                    let get = |t: &Value, k: &str| t[k].as_str().unwrap_or("").to_string();
                    let mut t: Vec<Title> = v.iter().map(|t| Title { id: get(t, "id"), on: get(t, "on"), name: get(t, "name") }).collect();
                    t.sort_by_key(|t| t.name.to_lowercase());
                    state.lock().unwrap().titles = t;
                }
            }
            changed();
        }
        if shot_due {
            next_shot = Instant::now() + Duration::from_millis(900);
            let r = b.call(&format!("shot {} 75 quiet", if gamepad { "gamepad" } else { "tv" }), b"", 8)
                .and_then(|jpeg| decode(&jpeg).map_err(|e| format!("unreadable image: {e}")));
            let mut s = state.lock().unwrap();
            match r {
                Ok((w, h, px)) => {
                    s.frame = Some(Frame { gamepad, w, h, bgra: Arc::new(px) });
                    s.frame_no += 1;
                    s.frame_error.clear();
                }
                Err(e) => {
                    s.frame_error = e;
                    next_shot = Instant::now() + Duration::from_secs(2);
                }
            }
            drop(s);
            changed();
        }
        if log_due {
            next_log = Instant::now() + Duration::from_secs(4);
            if let Ok(d) = b.call("log 24576 quiet", b"", 10) {
                let t = String::from_utf8_lossy(&d);
                let mut v: Vec<String> = t.lines().rev().filter(|l| !l.is_empty()).take(150).map(String::from).collect();
                if d.len() >= 24000 {
                    v.pop(); // the first line may arrive cut
                }
                state.lock().unwrap().log = v;
                changed();
            }
        }
    }
}

fn decode(jpeg: &[u8]) -> windows::core::Result<(u32, u32, Vec<u8>)> {
    unsafe {
        let f: IWICImagingFactory = CoCreateInstance(&CLSID_WICImagingFactory, None, CLSCTX_INPROC_SERVER)?;
        let stream = f.CreateStream()?;
        stream.InitializeFromMemory(jpeg)?;
        let dec = f.CreateDecoderFromStream(&stream, std::ptr::null(), WICDecodeMetadataCacheOnDemand)?;
        let conv = f.CreateFormatConverter()?;
        conv.Initialize(&dec.GetFrame(0)?, &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, None, 0.0, WICBitmapPaletteTypeCustom)?;
        let (mut w, mut h) = (0, 0);
        conv.GetSize(&mut w, &mut h)?;
        let mut px = vec![0u8; (w * h * 4) as usize];
        conv.CopyPixels(std::ptr::null(), w * 4, &mut px)?;
        Ok((w, h, px))
    }
}
