//! Encrypted connection with the plugin (WUB2 protocol, explained in docs/ARCHITECTURE.md).
use crate::store::Lock;
use hmac::{Hmac, KeyInit, Mac};
use sha2::{Digest, Sha256};
use snow::{params::*, resolvers::{CryptoResolver, DefaultResolver}, types, Builder, TransportState};
use std::{io::{ErrorKind, Read, Write}, net::{SocketAddr, TcpStream}, time::{Duration, Instant}};
use windows::core::w;
use windows::Win32::Security::Cryptography::{BCryptGenRandom, BCRYPT_USE_SYSTEM_PREFERRED_RNG};

pub const PORT: u16 = 4810;
pub const BUSY: &str = "another command is using the console";
pub const OLD: &str = "the console has an older plugin, without encryption: update it and restart the console";
const CLOSED: &str = "the console closed the connection (different key, or an app is closing)";
const STRANGER: &str = "what answered is not CafeDeckPilot";
const UNREADABLE: &str = "unreadable response";
const FALSE: &str = "the response is not authentic";

/// Encrypted parts: 4 bytes of header, up to this much data, zeros up to a multiple of 256 and a tag of 16 bytes
const PART: usize = 16380;

pub fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}

pub fn unhex(s: &str) -> Option<Vec<u8>> {
    (0..s.len()).step_by(2).map(|i| u8::from_str_radix(s.get(i..i + 2)?, 16).ok()).collect()
}

pub fn sha256(b: &[u8]) -> String {
    hex(&Sha256::digest(b))
}

pub fn random() -> Result<[u8; 32], String> {
    let mut b = [0u8; 32];
    unsafe { BCryptGenRandom(None, &mut b, BCRYPT_USE_SYSTEM_PREFERRED_RNG) }.ok().map_err(|e| e.to_string())?;
    Ok(b)
}

fn hmac(key: &str, data: &[&[u8]]) -> Hmac<Sha256> {
    let mut m = Hmac::<Sha256>::new_from_slice(key.as_bytes()).unwrap();
    data.iter().for_each(|d| m.update(d));
    m
}

/// The time limit is for the whole message, even if it arrives drop by drop
struct Line {
    s: TcpStream,
    end: Instant,
}

impl Line {
    fn left(&self) -> Result<Option<Duration>, String> {
        let left = self.end.saturating_duration_since(Instant::now());
        if left < Duration::from_millis(1) { Err("the console stopped responding".into()) } else { Ok(Some(left)) }
    }

    fn read(&mut self, data: &mut [u8]) -> Result<(), String> {
        let mut done = 0;
        while done < data.len() {
            let _ = self.s.set_read_timeout(self.left()?);
            match self.s.read(&mut data[done..]) {
                Ok(0) => return Err(CLOSED.into()),
                Ok(n) => done += n,
                Err(e) if matches!(e.kind(), ErrorKind::WouldBlock | ErrorKind::TimedOut | ErrorKind::Interrupted) => {}
                Err(_) => return Err(CLOSED.into()),
            }
        }
        Ok(())
    }

    fn write(&mut self, data: &[u8]) -> Result<(), String> {
        let mut done = 0;
        while done < data.len() {
            let _ = self.s.set_write_timeout(self.left()?);
            match self.s.write(&data[done..]) {
                Ok(n) if n > 0 => done += n,
                Err(e) if matches!(e.kind(), ErrorKind::WouldBlock | ErrorKind::TimedOut | ErrorKind::Interrupted) => {}
                _ => return Err("the connection was lost".into()),
            }
        }
        Ok(())
    }

    /// Length (2 bytes) and message
    fn frame(&mut self) -> Result<Vec<u8>, String> {
        let mut size = [0u8; 2];
        self.read(&mut size)?;
        let mut data = vec![0u8; u16::from_be_bytes(size) as usize];
        self.read(&mut data)?;
        Ok(data)
    }
}

/// snow does the calculations, and Windows gives the random numbers
struct Pieces;

impl types::Random for Pieces {
    fn try_fill_bytes(&mut self, out: &mut [u8]) -> Result<(), snow::Error> {
        unsafe { BCryptGenRandom(None, out, BCRYPT_USE_SYSTEM_PREFERRED_RNG) }.ok().map_err(|_| snow::Error::Rng)
    }
}

impl CryptoResolver for Pieces {
    fn resolve_rng(&self) -> Option<Box<dyn types::Random>> {
        Some(Box::new(Pieces))
    }
    fn resolve_dh(&self, choice: &DHChoice) -> Option<Box<dyn types::Dh>> {
        DefaultResolver.resolve_dh(choice)
    }
    fn resolve_hash(&self, choice: &HashChoice) -> Option<Box<dyn types::Hash>> {
        DefaultResolver.resolve_hash(choice)
    }
    fn resolve_cipher(&self, choice: &CipherChoice) -> Option<Box<dyn types::Cipher>> {
        DefaultResolver.resolve_cipher(choice)
    }
}

/// Noise protocol: both sides prove that they have the key, and agree on new ones that are only good for this connection
fn handshake(line: &mut Line, key: &str, greeting: &[u8]) -> Result<TransportState, String> {
    let shared: [u8; 32] = hmac(key, &[b"CafeDeckPilot WUB2"]).finalize().into_bytes().into();
    let random = random()?;
    let mut run = || {
        let mut noise = Builder::with_resolver("Noise_NNpsk0_25519_ChaChaPoly_SHA256".parse()?, Box::new(Pieces)).psk(0, &shared)?.prologue(greeting)?.build_initiator()?;
        let mut hello = [0u8; 82];
        let n = noise.write_message(&random, &mut hello[2..])?;
        hello[..2].copy_from_slice(&(n as u16).to_be_bytes());
        let answer = match line.write(&hello[..2 + n]).and_then(|_| line.frame()) {
            Ok(a) => a,
            Err(e) => return Ok(Err(e)),
        };
        noise.read_message(&answer, &mut [])?;
        noise.into_transport_mode().map(Ok)
    };
    run().unwrap_or_else(|_: snow::Error| Err(FALSE.into()))
}

enum Wire {
    New(Box<TransportState>),
    /// Plugin 1.0.0 signs what it sends, but anybody can read it. Only good for updating it
    Old { key: String, nonce: String, count: u32 },
}

pub struct Bridge {
    line: Line, // closed before the lock is released
    wire: Wire,
    _lock: Lock,
}

impl Bridge {
    pub fn open(host: &str, port: u16, key: &str, wait: Duration) -> Result<Bridge, String> {
        let addr: SocketAddr = format!("{host}:{port}").parse().map_err(|_| format!("invalid address: {host}"))?;
        // The console serves one PC at a time: the window and the terminal take turns with this lock
        let lock = Lock::take(w!("Local\\CafeDeckPilot-connection"), wait).ok_or(BUSY)?;
        let s = TcpStream::connect_timeout(&addr, Duration::from_secs(4)).map_err(|_| format!("the console does not respond at {host}"))?;
        let _ = s.set_nodelay(true);
        let mut line = Line { s, end: Instant::now() + Duration::from_secs(5) };
        let mut greeting = [0u8; 38];
        line.read(&mut greeting)?;
        if greeting[37] != b'\n' || !greeting[5..37].iter().all(u8::is_ascii_hexdigit) {
            return Err(STRANGER.into());
        }
        let wire = match &greeting[..5] {
            b"WUB2 " => Wire::New(Box::new(handshake(&mut line, key, &greeting)?)),
            b"WUB1 " => Wire::Old { key: key.into(), nonce: String::from_utf8_lossy(&greeting[5..37]).into(), count: 0 },
            _ => return Err(STRANGER.into()),
        };
        Ok(Bridge { line, wire, _lock: lock })
    }

    pub fn old(&self) -> bool {
        matches!(self.wire, Wire::Old { .. })
    }

    /// Sends a command, with the file that goes after it if any, and waits for the reply
    pub fn call(&mut self, command: &str, body: &[u8], timeout: u64) -> Result<Vec<u8>, String> {
        self.line.end = Instant::now() + Duration::from_secs(timeout);
        let (ok, data) = match &mut self.wire {
            Wire::New(noise) => {
                send(&mut self.line, noise, b'C', command.as_bytes())?;
                if !body.is_empty() {
                    send(&mut self.line, noise, b'F', body)?;
                }
                receive(&mut self.line, noise)?
            }
            // Pretending to be an old plugin must not be enough to see anything else
            Wire::Old { .. } if command != "status" && command != "reboot" && !command.starts_with("update ") => return Err(OLD.into()),
            Wire::Old { key, nonce, count } => {
                *count += 1;
                call_old(&mut self.line, key, nonce, *count, command, body)?
            }
        };
        if ok { Ok(data) } else { Err(String::from_utf8_lossy(&data).into_owned()) }
    }
}

fn send(line: &mut Line, noise: &mut TransportState, kind: u8, data: &[u8]) -> Result<(), String> {
    let mut out = vec![0u8; 2 + 4 + PART + 16];
    let mut rest = data;
    loop {
        let (now, later) = rest.split_at(rest.len().min(PART));
        // The exact length would give away what it is
        let mut plain = vec![0u8; (4 + now.len()).next_multiple_of(256)];
        plain[0] = kind;
        plain[1] = later.is_empty() as u8;
        plain[2..4].copy_from_slice(&(now.len() as u16).to_be_bytes());
        plain[4..4 + now.len()].copy_from_slice(now);
        let n = noise.write_message(&plain, &mut out[2..]).map_err(|e| e.to_string())?;
        out[..2].copy_from_slice(&(n as u16).to_be_bytes());
        line.write(&out[..2 + n])?;
        if later.is_empty() {
            return Ok(());
        }
        rest = later;
    }
}

/// (it went well, data)
fn receive(line: &mut Line, noise: &mut TransportState) -> Result<(bool, Vec<u8>), String> {
    let mut data = vec![];
    let mut plain = vec![0u8; u16::MAX as usize];
    loop {
        let sealed = line.frame().map_err(|e| if data.is_empty() || e != CLOSED { e } else { "the response arrived incomplete".into() })?;
        let n = noise.read_message(&sealed, &mut plain).map_err(|_| FALSE)?;
        let size = if n < 4 { usize::MAX } else { u16::from_be_bytes([plain[2], plain[3]]) as usize };
        let (kind, last) = (plain[0], plain[1] == 1);
        if size > n - n.min(4) || data.len() + size > 16 << 20 || !matches!(kind, b'R' | b'E') || (size == 0 && !last) {
            return Err(UNREADABLE.into());
        }
        data.extend_from_slice(&plain[4..4 + size]);
        if last {
            return Ok((kind == b'R', data));
        }
    }
}

fn call_old(line: &mut Line, key: &str, nonce: &str, count: u32, command: &str, body: &[u8]) -> Result<(bool, Vec<u8>), String> {
    let context = format!("{nonce}|{}|{count}", hex(&random()?[..8]));
    let mac = hex(&hmac(key, &[format!("C|{context}|{command}").as_bytes()]).finalize().into_bytes());
    let id = context.split('|').nth(1).unwrap_or("");
    line.write(format!("{count} {id} {mac} {command}\n").as_bytes())?;
    line.write(body)?;
    let mut head = vec![];
    while head.last() != Some(&b'\n') && head.len() < 200 {
        let mut c = [0u8; 1];
        line.read(&mut c)?;
        head.push(c[0]);
    }
    let head = String::from_utf8_lossy(&head).trim_end().to_string();
    let p: Vec<&str> = head.split(' ').collect();
    let size = p.get(1).and_then(|s| s.parse::<usize>().ok()).filter(|n| p.len() == 3 && *n <= 1 << 20).ok_or(UNREADABLE)?;
    let mut data = vec![0u8; size];
    line.read(&mut data)?;
    hmac(key, &[format!("S|{context}|{}|", p[0]).as_bytes(), &data]).verify_slice(&unhex(p[2]).unwrap_or_default()).map_err(|_| FALSE)?;
    Ok((p[0] == "OK", data))
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A plugin that sends rubbish, but has the key: nothing it sends can break the program
    #[test]
    fn damaged_replies_are_rejected() {
        let reply = |plain: &[u8]| {
            let server = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
            let addr = server.local_addr().unwrap();
            let build = || Builder::with_resolver("Noise_NN_25519_ChaChaPoly_SHA256".parse().unwrap(), Box::new(Pieces));
            let (mut a, mut b) = (build().build_initiator().unwrap(), build().build_responder().unwrap());
            let (mut x, mut y) = ([0u8; 200], [0u8; 200]);
            let n = a.write_message(&[], &mut x).unwrap();
            b.read_message(&x[..n], &mut y).unwrap();
            let n = b.write_message(&[], &mut x).unwrap();
            a.read_message(&x[..n], &mut y).unwrap();
            let (mut a, mut b) = (a.into_transport_mode().unwrap(), b.into_transport_mode().unwrap());
            let mut sealed = vec![0u8; plain.len() + 16];
            b.write_message(plain, &mut sealed).unwrap();
            let mut line = Line { s: TcpStream::connect(addr).unwrap(), end: Instant::now() + Duration::from_secs(5) };
            let mut s = server.accept().unwrap().0;
            s.write_all(&(sealed.len() as u16).to_be_bytes()).unwrap();
            s.write_all(&sealed).unwrap();
            drop(s);
            receive(&mut line, &mut a)
        };
        assert_eq!(reply(b"R\x01\x00\x02hi"), Ok((true, b"hi".to_vec())));
        assert_eq!(reply(b"E\x01\x00\x02hi__"), Ok((false, b"hi".to_vec())));
        for bad in [&b""[..], b"R", b"R\x01\x00", b"R\x01\x00\x03hi", b"R\x01\xff\xffhi", b"X\x01\x00\x02hi", b"R\x00\x00\x00"] {
            assert_eq!(reply(bad), Err(UNREADABLE.into()), "{bad:?}");
        }
        assert_eq!(reply(b"R\x00\x00\x02hi"), Err("the response arrived incomplete".into()));
    }

    #[test]
    fn hexadecimal() {
        assert_eq!(unhex("00ff7A"), Some(vec![0, 255, 122]));
        for bad in ["0", "0g", "ñ", "0ñ"] {
            assert_eq!(unhex(bad), None);
        }
    }
}
