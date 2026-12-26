//! The commands. Both the terminal and the window buttons go through here.
use crate::{bridge::*, store};
use serde_json::{json, Value};
use std::{fs, io::Read, net::{Ipv4Addr, SocketAddr, TcpStream, UdpSocket}, path::Path, time::{Duration, Instant}};

pub const HELP: &str = "CafeDeckPilot: see and control your Wii U over the local network.

  (no arguments)                   open the window
  setup D: [--new-key]             copy the key to the SD card; if there is none yet, create it
  find                             find the console on the network and save its address
  status | titles | menu | reboot | shutdown
  launch <id> [--wait 75]          open an app and check that it opened (0: do not check)
  press A [B ...] [--ms 100]
  stick l|r <x> <y> [--ms 300]     axes from -100 to 100
  touch <x> <y> [--ms 100]         GamePad screen in 1280x720
  shot [tv|gamepad] [-o file.jpg]
  update [plugin.wps]              update the plugin (without a file, the one next to the program)
  log [--sd D:] [-n 60]            console log, over the network or from the SD card
  note <text>                      show a message in the window
  ls [/mlc/usr/title]              list a folder (slc, mlc, usb, slccmpt, disc, sd)
  tree <folder> [-n 300]           list a folder and everything inside it
  get <path>                       copy a file or folder to the PC, into 'files'";

pub const BUTTONS: [(&str, u32); 18] = [
    ("A", 0x8000), ("B", 0x4000), ("X", 0x2000), ("Y", 0x1000), ("LEFT", 0x800), ("RIGHT", 0x400), ("UP", 0x200), ("DOWN", 0x100),
    ("ZL", 0x80), ("ZR", 0x40), ("L", 0x20), ("R", 0x10), ("PLUS", 8), ("MINUS", 4), ("HOME", 2), ("TV", 0x10000), ("STICK_R", 0x20000), ("STICK_L", 0x40000),
];

pub struct Out {
    pub text: String,
    pub file: Option<String>,
}

fn text(s: impl Into<String>) -> Result<Out, String> {
    Ok(Out { text: s.into(), file: None })
}

pub fn tracked(who: &str, args: &[String]) -> Result<String, String> {
    if args[0] == "note" {
        store::note(who, &args[1..].join(" "));
        return Ok("Shown in the window.".into());
    }
    let t = store::Track::begin(who, &args.join(" "));
    let r = execute(args);
    t.end(who, r.as_ref().err().map(|s| s.as_str()), r.as_ref().ok().and_then(|o| o.file.as_deref()));
    r.map(|o| o.text)
}

pub fn connect(wait: Duration) -> Result<Bridge, String> {
    let c = store::load()?;
    let key = store::key(&c)?;
    let host = c["host"].as_str().ok_or("the console address is not known yet: search for it")?;
    Bridge::open(host, c["port"].as_u64().unwrap_or(PORT as u64) as u16, &key, wait)
}

pub fn call_json(b: &mut Bridge, cmd: &str, timeout: u64) -> Result<Value, String> {
    // File names may contain bytes that are not UTF-8
    serde_json::from_str(&String::from_utf8_lossy(&b.call(cmd, b"", timeout)?)).map_err(|_| "unreadable response".into())
}

#[derive(Clone)]
pub struct Entry {
    pub name: String,
    pub dir: bool,
    pub size: u64,
}

pub fn encode(path: &str) -> String {
    let p = if path.starts_with('/') { path.to_string() } else { format!("/{path}") };
    p.bytes().map(|b| if b.is_ascii_alphanumeric() || b"-_./".contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") }).collect()
}

pub fn list(b: &mut Bridge, path: &str) -> Result<Vec<Entry>, String> {
    let v = call_json(b, &format!("ls {}", encode(path)), 60)?;
    let mut e: Vec<Entry> = v.as_array().ok_or("unreadable response")?.iter().map(|x| Entry {
        name: x["n"].as_str().unwrap_or("").into(), dir: x["d"] == 1, size: x["s"].as_u64().unwrap_or(0),
    }).collect();
    if path != "/" {
        e.sort_by_key(|x| (!x.dir, x.name.to_lowercase()));
    }
    Ok(e)
}

pub fn human(n: u64) -> String {
    match n {
        0..=1023 => format!("{n} B"),
        1024..=1048575 => format!("{:.1} KB", n as f64 / 1024.0),
        1048576..=1073741823 => format!("{:.1} MB", n as f64 / 1048576.0),
        _ => format!("{:.2} GB", n as f64 / 1073741824.0),
    }
}

/// Walks a folder. Returns (path, size, is folder) and whether the limit cut it short.
fn walk(path: &str, max: usize) -> Result<(Vec<(String, u64, bool)>, bool), String> {
    let base = format!("/{}", path.trim_matches('/'));
    let (mut out, mut todo) = (vec![], vec![base]);
    let mut b = connect(Duration::from_secs(60))?;
    let mut calls = 0;
    while let Some(dir) = todo.pop() {
        calls += 1;
        if calls % 20 == 0 {
            // Let go of the console now and then so the window stays alive
            drop(b);
            b = connect(Duration::from_secs(60))?;
        }
        let mut subs = vec![];
        for e in list(&mut b, &dir)? {
            let p = format!("{}/{}", dir.trim_end_matches('/'), e.name);
            if out.len() >= max {
                return Ok((out, true));
            }
            if e.dir {
                subs.push(p.clone());
            }
            out.push((p, e.size, e.dir));
        }
        todo.extend(subs.into_iter().rev());
    }
    Ok((out, false))
}

/// Path inside 'files'. The names come from the console: they can never leave that folder.
pub fn local(path: &str) -> Result<std::path::PathBuf, String> {
    let mut p = store::root().join("files");
    for part in path.split('/').filter(|s| !s.is_empty()) {
        let clean: String = part.chars().map(|c| if c < ' ' || "<>:\"\\|?*".contains(c) { '_' } else { c }).collect();
        if clean.trim_matches(['.', ' ']).is_empty() {
            return Err(format!("invalid name: {part}"));
        }
        p.push(clean.trim_end_matches(['.', ' ']));
    }
    Ok(p)
}

fn fetch(path: &str, size: u64) -> Result<std::path::PathBuf, String> {
    let to = local(path)?;
    fs::create_dir_all(to.parent().unwrap()).map_err(|e| e.to_string())?;
    let part = to.with_file_name(format!("{}.partial", to.file_name().unwrap().to_string_lossy()));
    let r = (|| {
        let mut f = fs::File::create(&part).map_err(|e| format!("could not create {}: {e}", part.display()))?;
        let mut done = 0u64;
        let mut b = connect(Duration::from_secs(60))?;
        while done < size {
            if done > 0 && done % (8 << 20) == 0 {
                drop(b);
                b = connect(Duration::from_secs(60))?;
            }
            let quiet = if done > 0 { " quiet" } else { "" };
            let d = b.call(&format!("read {} {done} {}{quiet}", encode(path), (size - done).min(1 << 20)), b"", 60)?;
            if d.is_empty() {
                return Err("the file ended earlier than expected".to_string());
            }
            std::io::Write::write_all(&mut f, &d).map_err(|e| format!("could not write on the PC: {e}"))?;
            done += d.len() as u64;
        }
        Ok(())
    })();
    if let Err(e) = r {
        let _ = fs::remove_file(&part);
        return Err(e);
    }
    fs::rename(&part, &to).map_err(|e| e.to_string())?;
    Ok(to)
}

fn get(path: &str) -> Result<Out, String> {
    let path = format!("/{}", path.trim_matches('/'));
    let st = call_json(&mut connect(Duration::from_secs(60))?, &format!("stat {}", encode(&path)), 30)?;
    let done = |to: std::path::PathBuf, msg: String| Ok(Out { text: format!("{msg}{}", to.display()), file: Some(to.display().to_string()) });
    if st["d"] != 1 {
        let n = st["s"].as_u64().unwrap_or(0);
        return done(fetch(&path, n)?, format!("Copied ({}): ", human(n)));
    }
    let (all, cut) = walk(&path, 5000)?;
    let files: Vec<_> = all.into_iter().filter(|x| !x.2).collect();
    let total: u64 = files.iter().map(|x| x.1).sum();
    if cut || total > 4 << 30 {
        return Err("the folder is too large: choose one inside it".into());
    }
    let to = local(&path)?;
    fs::create_dir_all(&to).map_err(|e| e.to_string())?;
    let mut bad = vec![];
    for (p, n, _) in &files {
        if let Err(e) = fetch(p, *n) {
            bad.push(format!("{p}: {e}"));
        }
    }
    if !bad.is_empty() {
        return Err(format!("only {} of {} files were copied: {}", files.len() - bad.len(), files.len(), bad[..bad.len().min(5)].join("; ")));
    }
    done(to, format!("Copied {} files ({}): ", files.len(), human(total)))
}

/// Splits "--option value" from the normal arguments
fn option(args: &mut Vec<String>, names: &[&str]) -> Result<Option<String>, String> {
    let Some(i) = args.iter().position(|a| names.contains(&a.as_str())) else { return Ok(None) };
    if i + 1 >= args.len() {
        return Err(format!("missing value for {}", args[i]));
    }
    args.remove(i);
    Ok(Some(args.remove(i)))
}

fn number(s: &str) -> Result<i32, String> {
    s.parse().map_err(|_| format!("'{s}' is not a number"))
}

fn execute(args: &[String]) -> Result<Out, String> {
    let mut a: Vec<String> = args[1..].to_vec();
    let ms = option(&mut a, &["--ms"])?.map(|s| number(&s)).transpose()?;
    let lines = option(&mut a, &["-n", "--lines"])?.map(|s| number(&s)).transpose()?.unwrap_or(60).max(1) as usize;
    let out = option(&mut a, &["-o", "--output"])?;
    let sd = option(&mut a, &["--sd"])?;
    let secs = option(&mut a, &["--wait"])?.map(|s| number(&s)).transpose()?.unwrap_or(75).clamp(0, 150) as u64;
    let cmd = args[0].as_str();
    let wait = Duration::from_secs(60);
    let need = |n: usize| if a.len() == n { Ok(()) } else { Err(format!("invalid parameters for '{cmd}'")) };

    let command = match cmd {
        "find" => return find(),
        "ls" => {
            let path = a.first().map_or("/", |s| s.as_str());
            let v = list(&mut connect(wait)?, path)?;
            return text(v.iter().map(|e| if e.dir { format!("{:>10}  {}/", "", e.name) } else { format!("{:>10}  {}", human(e.size), e.name) }).collect::<Vec<_>>().join("\n"));
        }
        "tree" => {
            need(1)?;
            let (v, cut) = walk(&a[0], if lines == 60 { 300 } else { lines })?;
            let mut s = v.iter().map(|e| if e.2 { format!("{:>10}  {}/", "", e.0) } else { format!("{:>10}  {}", human(e.1), e.0) }).collect::<Vec<_>>().join("\n");
            if cut {
                s += "\n(there is more: use -n to see it)";
            }
            return text(s);
        }
        "get" => {
            need(1)?;
            return get(&a[0]);
        }
        "setup" => {
            let new = a.iter().position(|x| x == "--new-key").map(|i| a.remove(i)).is_some();
            if a.len() != 1 {
                return Err("invalid parameters for 'setup'".into());
            }
            return setup(&a[0], new);
        }
        "log" => {
            let data = match sd {
                Some(d) => {
                    let p = format!("{}/wiiu/CafeDeckPilot/log.txt", d.trim_end_matches(['\\', '/']));
                    fs::read(&p).map_err(|e| format!("could not read {p}: {e}"))?
                }
                None => connect(wait)?.call("log 524288", b"", 30)?,
            };
            let path = store::root().join("logs").join(format!("wiiu-{}.log", store::stamp()));
            let _ = fs::create_dir_all(path.parent().unwrap());
            fs::write(&path, &data).map_err(|e| e.to_string())?;
            let all = String::from_utf8_lossy(&data);
            let v: Vec<&str> = all.lines().collect();
            return text(format!("{}\n[full log in {}]", v[v.len().saturating_sub(lines)..].join("\n"), path.display()));
        }
        "titles" => {
            let v = call_json(&mut connect(wait)?, "titles", 120)?;
            let mut rows: Vec<(String, String)> = v.as_array().into_iter().flatten().map(|t| {
                let s = |k: &str| t[k].as_str().unwrap_or("").to_string();
                (s("name").to_lowercase(), format!("{} {:6} {}", s("id"), s("on"), s("name")))
            }).collect();
            rows.sort();
            return text(rows.into_iter().map(|r| r.1).collect::<Vec<_>>().join("\n"));
        }
        "shot" => {
            let screen = a.first().map_or("tv", |s| s.as_str());
            if !matches!(screen, "tv" | "gamepad") {
                return Err("the screen must be tv or gamepad".into());
            }
            let data = connect(wait)?.call(&format!("shot {screen} 85"), b"", 30)?;
            let path = out.map_or_else(|| store::root().join("captures").join(format!("{}-{screen}.jpg", store::stamp())), Into::into);
            if let Some(d) = path.parent() {
                let _ = fs::create_dir_all(d);
            }
            fs::write(&path, data).map_err(|e| format!("could not save the capture: {e}"))?;
            let full = std::path::absolute(&path).unwrap_or(path).display().to_string();
            return Ok(Out { text: full.clone(), file: Some(full) });
        }
        "update" => {
            return update(&a);
        }
        "status" | "menu" | "reboot" | "shutdown" => {
            need(0)?;
            cmd.to_string()
        }
        "launch" => {
            need(1)?;
            return launch(&a[0].to_lowercase(), secs);
        }
        "press" => {
            let mut mask = 0;
            for b in &a {
                let name = b.to_uppercase();
                mask |= BUTTONS.iter().find(|x| x.0 == name).ok_or(format!("there is no '{b}' button"))?.1;
            }
            if mask == 0 {
                return Err("say which button to press".into());
            }
            format!("press {mask} {}", ms.unwrap_or(100))
        }
        "stick" => {
            need(3)?;
            format!("stick {} {} {} {}", a[0], number(&a[1])?, number(&a[2])?, ms.unwrap_or(300))
        }
        "touch" => {
            need(2)?;
            format!("touch {} {} {}", number(&a[0])?, number(&a[1])?, ms.unwrap_or(100))
        }
        _ => return Err(format!("there is no '{cmd}' command (use --help)")),
    };
    let v = call_json(&mut connect(wait)?, &command, 30)?;
    if v["delivered"] == json!(false) {
        return Err("the current screen did not read the GamePad: the press did not arrive".into());
    }
    text(if v.as_object().map_or(true, |o| o.is_empty()) { "Done.".into() } else { v.to_string() })
}

/// The console accepts the command before opening anything, so the only proof is what ends up open
fn launch(id: &str, secs: u64) -> Result<Out, String> {
    let quick = |cmd: &str| call_json(&mut connect(Duration::from_secs(60))?, cmd, 8);
    let before = quick("status quiet")?["app_starts"].as_u64();
    quick(&format!("launch {id}"))?;
    if secs == 0 {
        return text("Done.");
    }
    let end = Instant::now() + Duration::from_secs(secs);
    let (mut lost, mut other, mut last) = (false, None::<Instant>, Err(String::new()));
    while Instant::now() < end {
        std::thread::sleep(Duration::from_millis(700));
        last = quick("status quiet");
        let Ok(v) = &last else {
            (lost, other) = (true, None);
            continue;
        };
        // Older plugins do not count: losing the connection is the next best sign
        if !before.zip(v["app_starts"].as_u64()).map_or(lost, |(a, b)| a != b) {
            continue;
        }
        if v["title_id"].as_str().is_some_and(|t| t.eq_ignore_ascii_case(id)) {
            return text(format!("{} is open.", name(v)));
        }
        // Something else started: it may be just a step on the way
        if other.get_or_insert_with(Instant::now).elapsed() > Duration::from_secs(6) {
            break;
        }
    }
    Err(match last {
        Ok(v) => format!("it did not open: the console has {} open", name(&v)),
        Err(e) => format!("could not confirm that it opened: {e}"),
    })
}

fn name(status: &Value) -> String {
    status["title"].as_str().unwrap_or("").split_whitespace().collect::<Vec<_>>().join(" ")
}

fn update(a: &[String]) -> Result<Out, String> {
    let file = match a {
        [] => {
            let f = std::env::current_exe().map_err(|e| e.to_string())?.with_file_name("CafeDeckPilot.wps");
            if !f.exists() {
                return Err("CafeDeckPilot.wps is not next to this program: it comes in the same download".into());
            }
            f
        }
        [f] => f.into(),
        _ => return Err("invalid parameters for 'update'".into()),
    };
    let data = fs::read(&file).map_err(|e| format!("could not read {}: {e}", file.display()))?;
    let mut b = connect(Duration::from_secs(60))?;
    // If the console only lets the PC watch, there will be no question
    if !b.old() && call_json(&mut b, "status quiet", 15)?["view_reason"] != "setting" {
        eprintln!("Accept it on the console: hold L, R and + on the GamePad. You have one minute.");
    }
    b.call(&format!("update {} {}", data.len(), sha256(&data)), &data, 150)?;
    text("Plugin updated. It will be used after a restart (reboot).")
}

fn setup(drive: &str, new: bool) -> Result<Out, String> {
    let base = format!("{}/wiiu", drive.trim_end_matches(['\\', '/']));
    if !Path::new(&base).join("environments/aroma/plugins").is_dir() {
        return Err(format!("{drive} does not look like the SD card of a Wii U with Aroma"));
    }
    let dir = Path::new(&base).join("CafeDeckPilot");
    let own = store::key(&store::load()?).ok();
    // The card decides: the other PCs that use it must still be able to connect
    let card = fs::read_to_string(dir.join("key.txt")).ok().map(|s| s.trim().to_string()).filter(|s| s.len() == 64 && s.bytes().all(|c| matches!(c, b'0'..=b'9' | b'a'..=b'f')));
    let taken = !new && card.is_some() && card != own;
    let key = match card.or(own) {
        Some(k) if !new => k,
        _ => hex(&random()?),
    };
    fs::create_dir_all(&dir).and_then(|_| fs::write(dir.join("key.txt"), format!("{key}\n"))).map_err(|e| format!("could not write to the SD card: {e}"))?;
    store::set_key(&key, false)?;
    text(if taken { "This PC now uses the key that was on the SD card. To create a new one, add --new-key." } else { "Key saved on the SD card and on the PC." })
}

fn find() -> Result<Out, String> {
    let c = store::load()?;
    let key = store::key(&c)?;
    // UDP: it only picks the network interface, nothing is sent
    let ip = UdpSocket::bind("0.0.0.0:0").and_then(|s| s.connect("192.0.2.1:9").and_then(|_| s.local_addr())).map_err(|_| "this PC has no network")?.ip();
    let std::net::IpAddr::V4(ip) = ip else { return Err("this PC does not use IPv4".into()) };
    if !ip.is_private() {
        return Err("this PC is not on a private local network".into());
    }
    let o = ip.octets();
    let port = c["port"].as_u64().unwrap_or(PORT as u64) as u16;
    let probes: Vec<_> = (1..255u8).filter(|n| *n != o[3]).map(|n| {
        let host = Ipv4Addr::new(o[0], o[1], o[2], n);
        let t = std::thread::Builder::new().stack_size(128 * 1024).spawn(move || {
            let mut s = TcpStream::connect_timeout(&SocketAddr::from((host, port)), Duration::from_millis(1500)).ok()?;
            s.set_read_timeout(Some(Duration::from_secs(3))).ok()?;
            let mut b = [0u8; 5];
            s.read_exact(&mut b).ok()?;
            matches!(&b, b"WUB1 " | b"WUB2 ").then(|| host.to_string())
        });
        t
    }).collect();
    let found: Vec<String> = probes.into_iter().filter_map(|t| t.ok()?.join().ok()?).collect();
    for host in found {
        // Only the one that proves it has the same key counts
        std::thread::sleep(Duration::from_millis(300));
        let info = Bridge::open(&host, port, &key, Duration::from_secs(20)).and_then(|mut b| call_json(&mut b, "status", 10));
        if let Ok(info) = info {
            store::set("host", json!(host))?;
            return text(format!("Console found at {host}\n{info}"));
        }
    }
    Err("the console was not found. Check that it is on, in Wii U mode and on this same network".into())
}
