//! CafeDeckPilot for Windows. Without arguments it opens the window; with arguments it runs one command and exits.
//! Copyright (C) 2026 Hailey_SS (@HaiScS). License: GPL-3.0-only.
#![windows_subsystem = "windows"]
mod bridge;
mod gfx;
mod i18n;
mod ops;
mod store;
mod ui;
mod worker;

use windows::Win32::System::Console::{AttachConsole, GetStdHandle, ATTACH_PARENT_PROCESS, STD_OUTPUT_HANDLE};

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.is_empty() {
        return ui::run();
    }
    unsafe {
        // Unless the output is redirected, write to the terminal it was started from
        if GetStdHandle(STD_OUTPUT_HANDLE).map_or(true, |h| h.is_invalid()) {
            let _ = AttachConsole(ATTACH_PARENT_PROCESS);
        }
    }
    if matches!(args[0].as_str(), "-h" | "--help" | "help") {
        return println!("{}", ops::HELP);
    }
    // The window shows who asked for each action. Other AI agents and scripts can set their own name.
    let who = std::env::var("CAFEDECKPILOT_WHO").ok().filter(|s| !s.trim().is_empty());
    let who = who.unwrap_or_else(|| if std::env::var_os("CLAUDECODE").is_some() { "Claude" } else { "terminal" }.into());
    match ops::tracked(&who, &args) {
        Ok(text) => println!("{text}"),
        Err(e) => {
            eprintln!("Error: {e}");
            std::process::exit(1);
        }
    }
}
