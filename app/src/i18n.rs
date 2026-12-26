//! Window languages: the thirteen the Wii U offers. English is written in the code and is the key of every table
//! (`app/lang/*.json`), so a missing translation shows up in English. The command line is always in English.
use serde_json::Value;
use std::{collections::HashMap, fmt::Display, sync::{atomic::{AtomicUsize, Ordering}, OnceLock}};

pub struct Lang {
    pub code: &'static str,
    pub name: &'static str,
    /// Later files replace texts from the earlier ones: that is how regional variants work
    files: &'static [&'static str],
}

macro_rules! file {
    ($f:literal) => { include_str!(concat!("../lang/", $f, ".json")) };
}

pub const LANGS: [Lang; 13] = [
    Lang { code: "en-US", name: "English (United States)", files: &[] },
    Lang { code: "en-GB", name: "English (United Kingdom)", files: &[file!("en-GB")] },
    Lang { code: "fr-CA", name: "Français (Canada)", files: &[file!("fr-FR"), file!("fr-CA")] },
    Lang { code: "fr-FR", name: "Français (France)", files: &[file!("fr-FR")] },
    Lang { code: "de", name: "Deutsch", files: &[file!("de")] },
    Lang { code: "it", name: "Italiano", files: &[file!("it")] },
    Lang { code: "nl", name: "Nederlands", files: &[file!("nl")] },
    Lang { code: "pt-BR", name: "Português (Brasil)", files: &[file!("pt-BR")] },
    Lang { code: "pt-PT", name: "Português (Portugal)", files: &[file!("pt-PT")] },
    Lang { code: "ru", name: "Русский", files: &[file!("ru")] },
    Lang { code: "es-419", name: "Español (Latinoamérica)", files: &[file!("es-419")] },
    Lang { code: "es-ES", name: "Español (España)", files: &[file!("es-419"), file!("es-ES")] },
    Lang { code: "ja", name: "日本語", files: &[file!("ja")] },
];

type Table = HashMap<String, String>;
static CURRENT: AtomicUsize = AtomicUsize::new(0);

fn tables() -> &'static Vec<Table> {
    static T: OnceLock<Vec<Table>> = OnceLock::new();
    T.get_or_init(|| LANGS.iter().map(|l| l.files.iter().flat_map(|f| serde_json::from_str::<Table>(f).unwrap_or_default()).collect()).collect())
}

pub fn index(code: &str) -> Option<usize> {
    LANGS.iter().position(|l| l.code.eq_ignore_ascii_case(code))
}

pub fn current() -> usize {
    CURRENT.load(Ordering::Relaxed)
}

/// The language picked by the user; without one, the language of the console (the last one seen); without that, English.
pub fn apply(config: &Value) {
    let find = |k: &str| config[k].as_str().and_then(index);
    CURRENT.store(find("language").or_else(|| find("console_language")).unwrap_or(0), Ordering::Relaxed);
}

/// Marks a text that is translated later, where it is shown
pub const fn k(s: &'static str) -> &'static str {
    s
}

pub fn tr(key: &'static str) -> &'static str {
    tables()[current()].get(key).map_or(key, |s| s.as_str())
}

fn fill(text: &str, args: &[String]) -> String {
    args.iter().enumerate().fold(text.to_string(), |s, (i, a)| s.replace(&format!("{{{i}}}"), a))
}

/// `trf("Open {0}", &[&name])`
pub fn trf(key: &'static str, args: &[&dyn Display]) -> String {
    fill(tr(key), &args.iter().map(|a| a.to_string()).collect::<Vec<_>>())
}

/// Finds the values of "could not open {0}: {1}" in "could not open slc: BUSY"
fn unfill(template: &str, s: &str) -> Option<Vec<String>> {
    let mut parts = vec![];
    let mut rest = template;
    while let Some(i) = rest.find(&format!("{{{}}}", parts.len())) {
        parts.push(&rest[..i]);
        rest = &rest[i + 3..];
    }
    let mut s = s.strip_prefix(*parts.first()?)?;
    let mut out = vec![];
    for p in &parts[1..] {
        let i = s.find(p)?;
        out.push(s[..i].to_string());
        s = &s[i + p.len()..];
    }
    out.push(s.strip_suffix(rest)?.to_string());
    Some(out)
}

/// Translates an error from the console or from this program. Both write them in English, with the details already inside.
pub fn message(s: &str) -> String {
    let t = &tables()[current()];
    if let Some(x) = t.get(s) {
        return x.clone();
    }
    // Errors start with a lowercase letter; the most specific template wins
    t.iter()
        .filter(|(k, _)| k.contains("{0}") && k.starts_with(|c: char| c.is_ascii_lowercase()))
        .filter_map(|(k, v)| Some((k.len(), v, unfill(k, s)?)))
        .max_by_key(|x| x.0)
        .map_or(s.to_string(), |(_, v, a)| fill(v, &a.iter().map(|x| message(x)).collect::<Vec<_>>()))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::{collections::BTreeSet, sync::Mutex};
    static ONE: Mutex<()> = Mutex::new(());

    fn table(s: &str) -> Table {
        serde_json::from_str(s).unwrap()
    }
    fn keys() -> BTreeSet<String> {
        table(file!("de")).into_keys().collect()
    }
    fn holes(s: &str) -> Vec<&str> {
        let mut v: Vec<&str> = s.match_indices('{').map(|(i, _)| &s[i..i + 3]).collect();
        v.sort();
        v
    }

    #[test]
    fn every_language_has_every_text() {
        for l in LANGS.iter().filter(|l| !l.files.is_empty()) {
            if !l.code.starts_with("en") {
                let base: BTreeSet<String> = table(l.files[0]).into_keys().collect();
                assert_eq!(base, keys(), "{}", l.code);
            }
            for f in l.files {
                for (k, v) in table(f) {
                    assert!(keys().contains(&k), "{}: unknown text {k}", l.code);
                    assert!(!v.trim().is_empty(), "{}: empty {k}", l.code);
                    assert_eq!(holes(&k), holes(&v), "{}: {k}", l.code);
                }
            }
        }
    }

    #[test]
    fn texts_in_the_code_are_in_the_tables() {
        let all = keys();
        let mut seen = 0;
        for src in [include_str!("ui.rs"), include_str!("worker.rs")] {
            for call in ["tr(\"", "trf(\"", "k(\""] {
                for (i, _) in src.match_indices(call) {
                    if src[..i].ends_with(|c: char| c.is_alphanumeric() || c == '_') {
                        continue;
                    }
                    let s = &src[i + call.len()..];
                    let s = &s[..s.find('"').unwrap()];
                    assert!(all.contains(s), "not translated: {s}");
                    seen += 1;
                }
            }
        }
        assert!(seen > 90, "{seen}");
        // Errors sent by the console
        for src in [include_str!("../../plugin/src/backend.cpp"), include_str!("../../plugin/src/capture.cpp"), include_str!("../../plugin/src/files.cpp"), include_str!("../../plugin/src/session.cpp"), include_str!("../../plugin/src/guard.h")] {
            for call in ["fail(\"", "error(\"", "return \""] {
                for (i, _) in src.match_indices(call) {
                    let s = &src[i + call.len()..];
                    let s = &s[..s.find('"').unwrap()];
                    assert!(!s.contains(' ') || all.contains(s) || all.contains(&format!("{s}: {{0}}")), "not translated: {s}");
                }
            }
        }
        for s in [crate::bridge::BUSY, crate::bridge::OLD] {
            assert!(all.contains(s), "not translated: {s}");
        }
    }

    #[test]
    fn picks_the_language() {
        let _g = ONE.lock();
        for (cfg, code) in [
            (r#"{}"#, "en-US"),
            (r#"{"console_language":"es-419"}"#, "es-419"),
            (r#"{"language":"ja","console_language":"es-419"}"#, "ja"),
            (r#"{"language":"xx","console_language":"pt-BR"}"#, "pt-BR"),
        ] {
            apply(&serde_json::from_str(cfg).unwrap());
            assert_eq!(LANGS[current()].code, code);
        }
        apply(&Value::Null);
    }

    #[test]
    fn translates_errors_with_details() {
        let _g = ONE.lock();
        apply(&serde_json::from_str(r#"{"language":"es-419"}"#).unwrap());
        assert_eq!(message("could not open slc: BUSY"), "no se pudo abrir slc: BUSY");
        assert_eq!(message("could not open the folder: BUSY"), "no se pudo abrir la carpeta: BUSY");
        assert_eq!(message("only 1 of 3 files were copied: /a: that path does not exist"), "solo se copiaron 1 de 3 archivos: /a: that path does not exist");
        assert_eq!(message("something new"), "something new");
        apply(&Value::Null);
        assert_eq!(message("that path does not exist"), "that path does not exist");
    }

    /// At the minimum window size a list row leaves 218 units for these texts
    #[test]
    fn row_texts_fit_at_the_minimum_size() {
        let _g = ONE.lock();
        let src = include_str!("ui.rs");
        let mut texts: Vec<&str> = src.match_indices(" k(\"").map(|(i, _)| src[i + 4..].split('"').next().unwrap()).collect();
        texts.extend(["Press again to copy it to the PC", "Press again to open", "Protected: open it from the console"]);
        assert!(texts.len() >= 40);
        let mut long = vec![];
        for (i, l) in LANGS.iter().enumerate() {
            CURRENT.store(i, Ordering::Relaxed);
            let g = crate::gfx::Gfx::new().unwrap();
            for t in &texts {
                let s = tables()[i].get(*t).map_or(*t, |s| s.as_str());
                let w = g.width(s, crate::gfx::F::Small);
                if w > 218.0 {
                    long.push(format!("{}: {s} ({w})", l.code));
                }
            }
            // The two buttons of the Apps tab, and their options
            for (t, f) in [("Sort by", crate::gfx::F::Small), ("Group by", crate::gfx::F::Small), ("Name", crate::gfx::F::Body), ("Type", crate::gfx::F::Body), ("(None)", crate::gfx::F::Body)] {
                let s = tables()[i].get(t).map_or(t, |s| s.as_str());
                let (w, max) = (g.width(s, f), if t.ends_with("by") { 96.0 } else { 86.0 });
                if w > max {
                    long.push(format!("{}: {s} ({w})", l.code));
                }
            }
        }
        apply(&Value::Null);
        assert!(long.is_empty(), "{long:#?}");
    }
}
