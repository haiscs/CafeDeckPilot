//! Authenticated connection with the plugin (WUB1 protocol).
use hmac::{Hmac, Mac};
use sha2::{Digest, Sha256};
use std::{io::{BufRead, BufReader, Read, Write}, net::{SocketAddr, TcpStream}, time::Duration};
use windows::core::w;
use windows::Win32::Foundation::{CloseHandle, HANDLE, WAIT_ABANDONED, WAIT_OBJECT_0};
use windows::Win32::Security::Cryptography::{BCryptGenRandom, BCRYPT_USE_SYSTEM_PREFERRED_RNG};
use windows::Win32::System::Threading::{CreateMutexW, ReleaseMutex, WaitForSingleObject};

pub const PORT: u16 = 4810;

pub fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}

pub fn sha256(b: &[u8]) -> String {
    hex(&Sha256::digest(b))
}

pub fn random_hex(n: usize) -> Result<String, String> {
    let mut b = vec![0u8; n];
    unsafe { BCryptGenRandom(None, &mut b, BCRYPT_USE_SYSTEM_PREFERRED_RNG) }.ok().map_err(|e| e.to_string())?;
    Ok(hex(&b))
}

/// The console handles one connection at a time: the window and the terminal take turns with this lock.
struct Lock(HANDLE);

impl Lock {
    fn take(wait: Duration) -> Option<Lock> {
        unsafe {
            let h = CreateMutexW(None, false, w!("Local\\CafeDeckPilot-connection")).ok()?;
            let r = WaitForSingleObject(h, wait.as_millis() as u32);
            if r == WAIT_OBJECT_0 || r == WAIT_ABANDONED {
                return Some(Lock(h));
            }
            let _ = CloseHandle(h);
            None
        }
    }
}

impl Drop for Lock {
    fn drop(&mut self) {
        unsafe {
            let _ = ReleaseMutex(self.0);
            let _ = CloseHandle(self.0);
        }
    }
}

pub const BUSY: &str = "another command is using the console";

pub struct Bridge {
    io: BufReader<TcpStream>, // closed before the lock is released
    nonce: String,
    key: String,
    seq: u32,
    _lock: Lock,
}

impl Bridge {
    pub fn open(host: &str, port: u16, key: &str, wait: Duration) -> Result<Bridge, String> {
        let addr: SocketAddr = format!("{host}:{port}").parse().map_err(|_| format!("invalid address: {host}"))?;
        let lock = Lock::take(wait).ok_or(BUSY)?;
        let s = TcpStream::connect_timeout(&addr, Duration::from_secs(4)).map_err(|_| format!("the console does not respond at {host}"))?;
        let _ = s.set_nodelay(true);
        let _ = s.set_read_timeout(Some(Duration::from_secs(5)));
        let _ = s.set_write_timeout(Some(Duration::from_secs(30)));
        let mut b = Bridge { io: BufReader::new(s), nonce: String::new(), key: key.into(), seq: 0, _lock: lock };
        let hello = b.line()?;
        b.nonce = hello.strip_prefix("WUB1 ").ok_or("what answered is not CafeDeckPilot")?.to_string();
        Ok(b)
    }

    fn line(&mut self) -> Result<String, String> {
        let mut v = Vec::new();
        (&mut self.io).take(4096).read_until(b'\n', &mut v).map_err(|_| "the console stopped responding")?;
        if v.pop() != Some(b'\n') {
            return Err("the console closed the connection (different key, or an app is closing)".into());
        }
        String::from_utf8(v).map_err(|_| "unreadable response".into())
    }

    fn mac(&self, prefix: &str, data: &[u8]) -> Hmac<Sha256> {
        let mut m = Hmac::<Sha256>::new_from_slice(self.key.as_bytes()).unwrap();
        m.update(prefix.as_bytes());
        m.update(data);
        m
    }

    pub fn call(&mut self, command: &str, body: &[u8], timeout: u64) -> Result<Vec<u8>, String> {
        self.seq += 1;
        let cnonce = random_hex(8)?;
        let context = format!("{}|{}|{}", self.nonce, cnonce, self.seq);
        let mac = hex(&self.mac(&format!("C|{context}|{command}"), b"").finalize().into_bytes());
        let mut msg = format!("{} {cnonce} {mac} {command}\n", self.seq).into_bytes();
        msg.extend_from_slice(body);
        let _ = self.io.get_ref().set_read_timeout(Some(Duration::from_secs(timeout)));
        self.io.get_mut().write_all(&msg).map_err(|_| "the connection was lost")?;

        let head = self.line()?;
        let p: Vec<&str> = head.split(' ').collect();
        let size = p.get(1).and_then(|s| s.parse::<usize>().ok()).filter(|n| p.len() == 3 && *n <= 16 << 20).ok_or("unreadable response")?;
        let mut data = vec![0u8; size];
        self.io.read_exact(&mut data).map_err(|_| "the response arrived incomplete")?;
        let sent: Vec<u8> = (0..p[2].len() / 2).filter_map(|i| u8::from_str_radix(p[2].get(i * 2..i * 2 + 2)?, 16).ok()).collect();
        self.mac(&format!("S|{context}|{}|", p[0]), &data).verify_slice(&sent).map_err(|_| "the response is not authentic")?;
        if p[0] == "OK" { Ok(data) } else { Err(String::from_utf8_lossy(&data).into_owned()) }
    }
}
