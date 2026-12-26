//! Program files: settings, log, and the activity shared between the terminal and the window.
use serde_json::{json, Value};
use std::{fs, io::Write, path::PathBuf, sync::{Mutex, OnceLock}, time::{Instant, SystemTime, UNIX_EPOCH}};
use windows::Win32::System::SystemInformation::GetLocalTime;

pub fn config_path() -> &'static PathBuf {
    static P: OnceLock<PathBuf> = OnceLock::new();
    P.get_or_init(|| {
        if let Some(p) = std::env::var_os("CAFEDECKPILOT_CONFIG") {
            return p.into();
        }
        let exe = std::env::current_exe().unwrap_or_default();
        let dir = exe.parent().map(PathBuf::from).unwrap_or_default();
        // Looks upwards so it also works from the build folder
        dir.ancestors().take(5).map(|d| d.join("config.json")).find(|p| p.exists()).unwrap_or_else(|| dir.join("config.json"))
    })
}

pub fn root() -> PathBuf {
    config_path().parent().map(PathBuf::from).unwrap_or_default()
}

pub fn load() -> Result<Value, String> {
    match fs::read_to_string(config_path()) {
        Ok(s) => serde_json::from_str(&s).map_err(|e| format!("config.json is damaged: {e}")),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(json!({})),
        Err(e) => Err(format!("could not read config.json: {e}")),
    }
}

pub fn save(v: &Value) -> Result<(), String> {
    let tmp = config_path().with_extension("json.tmp");
    fs::write(&tmp, serde_json::to_string_pretty(v).unwrap())
        .and_then(|_| fs::rename(&tmp, config_path()))
        .map_err(|e| format!("could not save config.json: {e}"))
}

/// Changes one setting and keeps the rest. Null removes it.
pub fn set(key: &str, value: Value) -> Result<Value, String> {
    static ONE: Mutex<()> = Mutex::new(());
    let _guard = ONE.lock();
    let mut c = load()?;
    if value.is_null() {
        c.as_object_mut().map(|o| o.remove(key));
    } else {
        c[key] = value;
    }
    save(&c)?;
    Ok(c)
}

/// (date, time)
pub fn now() -> (String, String) {
    let t = unsafe { GetLocalTime() };
    (format!("{:04}-{:02}-{:02}", t.wYear, t.wMonth, t.wDay), format!("{:02}:{:02}:{:02}", t.wHour, t.wMinute, t.wSecond))
}

pub fn stamp() -> String {
    let (d, h) = now();
    format!("{}-{}", d.replace('-', ""), h.replace(':', ""))
}

pub fn epoch_ms() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_millis() as u64)
}

pub fn activity_path() -> PathBuf {
    root().join("logs").join("activity.jsonl")
}

fn append(path: PathBuf, old: &str, line: String) {
    let _ = fs::create_dir_all(path.parent().unwrap());
    if fs::metadata(&path).map_or(false, |m| m.len() > 1024 * 1024) {
        let _ = fs::rename(&path, path.with_file_name(old));
    }
    if let Ok(mut f) = fs::OpenOptions::new().create(true).append(true).open(path) {
        let _ = f.write_all(format!("{line}\n").as_bytes());
    }
}

fn event(v: Value) {
    append(activity_path(), "activity.old.jsonl", v.to_string());
}

pub fn note(who: &str, text: &str) {
    event(json!({"id": format!("{}-{}", std::process::id(), epoch_ms()), "ms": epoch_ms(), "at": now().1, "who": who, "state": "note", "text": text}));
}

/// A running command. It is written when it starts and when it ends, so the window can show it while it happens.
pub struct Track {
    id: String,
    cmd: String,
    start: Instant,
}

impl Track {
    pub fn begin(who: &str, cmd: &str) -> Track {
        let id = format!("{}-{}", std::process::id(), epoch_ms());
        event(json!({"id": id, "ms": epoch_ms(), "at": now().1, "who": who, "state": "start", "cmd": cmd}));
        Track { id, cmd: cmd.into(), start: Instant::now() }
    }
    pub fn end(self, who: &str, error: Option<&str>, file: Option<&str>) {
        let secs = self.start.elapsed().as_secs_f32();
        event(json!({"id": self.id, "state": if error.is_some() { "error" } else { "ok" }, "secs": secs, "text": error, "file": file}));
        let (d, h) = now();
        let line = match error {
            None => format!("{d} {h} ok    [{who}] {} ({secs:.2} s)", self.cmd),
            Some(e) => format!("{d} {h} ERROR [{who}] {} ({secs:.2} s): {e}", self.cmd),
        };
        append(root().join("logs").join("pc.log"), "pc.old.log", line);
    }
}
