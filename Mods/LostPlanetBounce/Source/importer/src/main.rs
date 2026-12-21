// Drag-and-drop equivalent of ImportTrack.ps1 / importer/import_track.py.

mod analysis;
mod fft;

use std::io::Write;
use std::path::{Path, PathBuf};
use std::process::Command;

struct TmpDir(PathBuf);

impl Drop for TmpDir {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let no_wait = args.iter().any(|a| a == "--no-wait");
    let pos: Vec<String> = args.iter().filter(|a| !a.starts_with("--")).cloned().collect();
    let code = run(&pos);
    if !no_wait {
        eprintln!();
        print_rainbow("Enjoy your sick beats.");
        eprintln!();
        eprint!("Press Enter to close this window...");
        let _ = std::io::stderr().flush();
        let mut line = String::new();
        let _ = std::io::stdin().read_line(&mut line);
    }
    std::process::exit(code);
}

#[cfg(windows)]
use console::print_rainbow;

#[cfg(windows)]
mod console {
    use std::io::Write;

    #[link(name = "kernel32")]
    extern "system" {
        fn GetStdHandle(which: i32) -> isize;
        fn GetConsoleMode(handle: isize, mode: *mut u32) -> i32;
        fn SetConsoleMode(handle: isize, mode: u32) -> i32;
        fn SetConsoleTextAttribute(handle: isize, attributes: u16) -> i32;
    }

    const STD_ERROR: i32 = -12;
    const ENABLE_VIRTUAL_TERMINAL_PROCESSING: u32 = 0x0004;

    /// Rainbow on whatever the stderr handle supports: 24-bit ANSI (Win10+
    /// conhost after enabling VT), legacy 16-color attributes, or plain text.
    pub fn print_rainbow(text: &str) {
        unsafe {
            let h = GetStdHandle(STD_ERROR);
            let mut mode = 0u32;
            if h <= 0 || GetConsoleMode(h, &mut mode) == 0 {
                eprintln!("{text}");
                return;
            }
            if SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0 {
                eprintln!("{}", super::rainbow(text));
                SetConsoleMode(h, mode);
            } else {
                let stops: [u16; 6] = [0x0C, 0x0E, 0x0A, 0x0B, 0x09, 0x0D];
                let n = text.chars().count().max(1);
                for (i, c) in text.chars().enumerate() {
                    SetConsoleTextAttribute(h, stops[(i * stops.len()) / n]);
                    let _ = write!(std::io::stderr(), "{c}");
                }
                let _ = std::io::stderr().flush();
                SetConsoleTextAttribute(h, 0x07);
                eprintln!();
            }
        }
    }
}

#[cfg(not(windows))]
fn print_rainbow(text: &str) {
    eprintln!("{text}");
}

/// Truecolor (24-bit ANSI) hue sweep; modern Windows consoles render this.
fn rainbow(text: &str) -> String {
    let chars: Vec<char> = text.chars().collect();
    let last = chars.len().saturating_sub(1).max(1) as f64;
    let mut out = String::new();
    for (i, c) in chars.iter().enumerate() {
        let (r, g, b) = hsv_rgb(i as f64 / last * 300.0);
        out.push_str(&format!("\x1b[38;2;{r};{g};{b}m{c}"));
    }
    out.push_str("\x1b[0m");
    out
}

fn hsv_rgb(hue: f64) -> (u8, u8, u8) {
    let h = hue / 60.0;
    let c = 255.0f64;
    let x = c * (1.0 - (h % 2.0 - 1.0).abs());
    let (r, g, b) = match h as u32 {
        0 => (c, x, 0.0),
        1 => (x, c, 0.0),
        2 => (0.0, c, x),
        3 => (0.0, x, c),
        4 => (x, 0.0, c),
        _ => (c, 0.0, x),
    };
    (r as u8, g as u8, b as u8)
}

fn run(pos: &[String]) -> i32 {
    eprintln!("Lost Planet Bounce track importer");
    eprintln!();
    if pos.is_empty() {
        eprintln!("Drag and drop an audio file (mp3, wav, flac, ogg...) onto this program.");
        eprintln!("It analyzes the track and writes track.wav, beats.txt and");
        eprintln!("track-analysis.json beside LostPlanetBounce.dll, replacing any previous");
        eprintln!("import. Close the game before importing.");
        return 1;
    }
    let source = PathBuf::from(&pos[0]);
    if !source.is_file() {
        eprintln!("Import failed: Audio file not found: {}", source.display());
        return 1;
    }
    let dest = if pos.len() > 1 {
        PathBuf::from(&pos[1])
    } else {
        let exe_dir = std::env::current_exe()
            .ok()
            .and_then(|p| p.parent().map(|d| d.to_path_buf()))
            .unwrap_or_else(|| PathBuf::from("."));
        if exe_dir.join("LostPlanetBounce.dll").is_file() {
            exe_dir
        } else if let Some(parent) = exe_dir.parent() {
            if parent.join("LostPlanetBounce.dll").is_file() {
                parent.to_path_buf()
            } else {
                exe_dir
            }
        } else {
            exe_dir
        }
    };
    match import(&source, &dest) {
        Ok((result, duration)) => {
            println!(
                "Imported {duration:.2}s; {:.2} BPM; {}; confidence {:.3}.",
                result.bpm, result.mode, result.confidence
            );
            println!("Close/restart LP2 after importing; F8 starts/pauses the track.");
            eprintln!("Wrote track.wav, beats.txt and track-analysis.json to:");
            eprintln!("{}", dest.display());
            0
        }
        Err(detail) => {
            eprintln!("Import failed: {detail}");
            1
        }
    }
}

fn run_ffmpeg(args: &[&str]) -> Result<Vec<u8>, String> {
    let out = match Command::new("ffmpeg").args(args).output() {
        Ok(out) => out,
        Err(_) => {
            return Err("FFmpeg is required for importing. Put ffmpeg.exe on PATH.".to_string())
        }
    };
    if !out.status.success() {
        return Err(String::from_utf8_lossy(&out.stderr).trim().to_string());
    }
    Ok(out.stdout)
}

fn import(source: &Path, dest: &Path) -> Result<(analysis::Analysis, f64), String> {
    std::fs::create_dir_all(dest).map_err(|e| e.to_string())?;
    let stamp = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_nanos())
        .unwrap_or(0);
    let tmp = dest.join(format!("lpb-import-{}-{stamp}", std::process::id()));
    std::fs::create_dir_all(&tmp).map_err(|e| e.to_string())?;
    let _guard = TmpDir(tmp.clone());
    let wav = tmp.join("track.wav");
    let src_s = source.to_string_lossy().into_owned();
    let wav_s = wav.to_string_lossy().into_owned();
    // Decode up to 601 seconds; refuse longer files instead of silently trimming them.
    run_ffmpeg(&[
        "-nostdin", "-v", "error", "-y", "-i", &src_s, "-vn", "-map_metadata", "-1", "-fflags",
        "+bitexact", "-t", "601", "-ac", "2", "-ar", "44100", "-c:a", "pcm_s16le", &wav_s,
    ])?;
    let wav_bytes = std::fs::read(&wav).map_err(|e| e.to_string())?;
    let (frames, rate) = parse_wav(&wav_bytes)?;
    let duration = frames as f64 / rate as f64;
    if !(2.0..=600.0).contains(&duration) || (wav_bytes.len() as u64) > 96 * 1024 * 1024 {
        return Err("Use a track between 2 seconds and 10 minutes, below 96 MiB decoded.".into());
    }
    // Analyze the exact decoded waveform used for playback, so decoder delay agrees.
    let raw = run_ffmpeg(&[
        "-nostdin", "-v", "error", "-i", &wav_s, "-ac", "1", "-ar", "11025", "-f", "f32le", "-",
    ])?;
    let mono: Vec<f32> = raw
        .chunks_exact(4)
        .map(|b| f32::from_le_bytes([b[0], b[1], b[2], b[3]]))
        .collect();
    let workers = std::thread::available_parallelism()
        .map(|n| n.get())
        .unwrap_or(1);
    let result = analysis::analyze(&mono, 11025.0, duration, workers)?;
    let beats: Vec<f64> = result.beats_ms.iter().map(|b| b / 1000.0).collect();
    if beats.len() < 2
        || !beats.iter().all(|b| b.is_finite())
        || !beats.windows(2).all(|w| w[1] > w[0])
    {
        return Err("Beat detection did not produce a valid beat sequence.".into());
    }
    let mut beatfile = String::new();
    beatfile.push_str("LPB_BEATS_1\n");
    beatfile.push_str(&format!("{:.8} {:.8} {}\n", result.bpm, duration, beats.len()));
    for beat in &beats {
        beatfile.push_str(&format!("{:.8}\n", beat));
    }
    std::fs::write(tmp.join("beats.txt"), beatfile.as_bytes()).map_err(|e| e.to_string())?;
    let source_sha = sha256_hex(&std::fs::read(source).map_err(|e| e.to_string())?);
    let wav_sha = sha256_hex(&wav_bytes);
    let name = source
        .file_name()
        .map(|n| n.to_string_lossy().into_owned())
        .unwrap_or_else(|| src_s.clone());
    let report = build_json(&result, &name, duration, &source_sha, &wav_sha);
    std::fs::write(tmp.join("track-analysis.json"), report).map_err(|e| e.to_string())?;
    // All preparation succeeds before replacing the previous imported track.
    for name in ["track.wav", "beats.txt", "track-analysis.json"] {
        std::fs::rename(tmp.join(name), dest.join(name)).map_err(|e| e.to_string())?;
    }
    Ok((result, duration))
}

fn parse_wav(bytes: &[u8]) -> Result<(u64, u64), String> {
    let bad = || "Decoded audio was not a 16-bit PCM WAV file.".to_string();
    if bytes.len() < 12 || &bytes[0..4] != b"RIFF" || &bytes[8..12] != b"WAVE" {
        return Err(bad());
    }
    let mut rate = 0u64;
    let mut block_align = 0u64;
    let mut data_frames = 0u64;
    let mut i = 12usize;
    while i + 8 <= bytes.len() {
        let tag = &bytes[i..i + 4];
        let size = u32::from_le_bytes([bytes[i + 4], bytes[i + 5], bytes[i + 6], bytes[i + 7]]) as usize;
        let body = i + 8;
        let avail = (bytes.len() - body).min(size);
        if tag == b"fmt " && avail >= 16 {
            let format = u16::from_le_bytes([bytes[body], bytes[body + 1]]);
            let bits = u16::from_le_bytes([bytes[body + 14], bytes[body + 15]]);
            rate = u32::from_le_bytes([bytes[body + 4], bytes[body + 5], bytes[body + 6], bytes[body + 7]]) as u64;
            block_align = u16::from_le_bytes([bytes[body + 12], bytes[body + 13]]) as u64;
            if format != 1 || bits != 16 || rate == 0 || block_align == 0 {
                return Err(bad());
            }
        } else if tag == b"data" {
            data_frames = avail as u64 / block_align.max(1);
        }
        i = body + size + (size & 1);
    }
    if rate == 0 || data_frames == 0 {
        return Err(bad());
    }
    Ok((data_frames, rate))
}

// Match Python json.dumps float rendering (repr of float: always a decimal point).
fn jf(v: f64) -> String {
    if v.fract() == 0.0 && v.abs() < 1e15 {
        format!("{v:.1}")
    } else {
        format!("{v}")
    }
}

fn jesc(s: &str) -> String {
    let mut o = String::new();
    for c in s.chars() {
        match c {
            '"' => o.push_str("\\\""),
            '\\' => o.push_str("\\\\"),
            '\u{8}' => o.push_str("\\b"),
            '\u{c}' => o.push_str("\\f"),
            '\n' => o.push_str("\\n"),
            '\r' => o.push_str("\\r"),
            '\t' => o.push_str("\\t"),
            c if (c as u32) < 0x20 || (c as u32) > 0x7e => {
                let cp = c as u32;
                if cp > 0xFFFF {
                    let v = cp - 0x10000;
                    o.push_str(&format!("\\u{:04x}\\u{:04x}", 0xD800 + (v >> 10), 0xDC00 + (v & 0x3FF)));
                } else {
                    o.push_str(&format!("\\u{cp:04x}"));
                }
            }
            c => o.push(c),
        }
    }
    o
}

fn build_json(
    r: &analysis::Analysis,
    source: &str,
    duration: f64,
    source_sha: &str,
    wav_sha: &str,
) -> String {
    let mut o = String::new();
    o.push_str("{\n  \"bpm\": ");
    o.push_str(&jf(r.bpm));
    if let Some(m) = r.measured_median_bpm {
        o.push_str(&format!(",\n  \"measured_median_bpm\": {}", jf(m)));
    }
    o.push_str(&format!(",\n  \"confidence\": {}", jf(r.confidence)));
    if let Some(t) = r.tempo_coherence {
        o.push_str(&format!(",\n  \"tempo_coherence\": {}", jf(t)));
    }
    o.push_str(&format!(",\n  \"mode\": \"{}\"", jesc(r.mode)));
    if let (Some(a), Some(b)) = (r.local_bpm_min, r.local_bpm_max) {
        o.push_str(&format!(",\n  \"local_bpm_min\": {}", jf(a)));
        o.push_str(&format!(",\n  \"local_bpm_max\": {}", jf(b)));
    }
    o.push_str(",\n  \"beats_ms\": [\n");
    for (i, b) in r.beats_ms.iter().enumerate() {
        if i > 0 {
            o.push_str(",\n");
        }
        o.push_str("    ");
        o.push_str(&jf(*b));
    }
    o.push_str("\n  ],");
    o.push_str(&format!("\n  \"source\": \"{}\",", jesc(source)));
    o.push_str(&format!("\n  \"duration_seconds\": {},", jf(duration)));
    o.push_str(&format!("\n  \"source_sha256\": \"{source_sha}\","));
    o.push_str(&format!("\n  \"pcm_wav_sha256\": \"{wav_sha}\","));
    o.push_str("\n  \"analyzer\": \"ViceBounce onset/tempo analysis version 4\"\n}\n");
    o
}

const K256: [u32; 64] = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
];

fn sha256_hex(data: &[u8]) -> String {
    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab,
        0x5be0cd19,
    ];
    let mut padded = data.to_vec();
    let bitlen = (data.len() as u64).wrapping_mul(8);
    padded.push(0x80);
    while padded.len() % 64 != 56 {
        padded.push(0);
    }
    padded.extend_from_slice(&bitlen.to_be_bytes());
    for block in padded.chunks_exact(64) {
        let mut w = [0u32; 64];
        for i in 0..16 {
            w[i] = u32::from_be_bytes([
                block[4 * i],
                block[4 * i + 1],
                block[4 * i + 2],
                block[4 * i + 3],
            ]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16]
                .wrapping_add(s0)
                .wrapping_add(w[i - 7])
                .wrapping_add(s1);
        }
        let mut v = h;
        for i in 0..64 {
            let s1 = v[4].rotate_right(6) ^ v[4].rotate_right(11) ^ v[4].rotate_right(25);
            let ch = (v[4] & v[5]) ^ ((!v[4]) & v[6]);
            let t1 = v[7]
                .wrapping_add(s1)
                .wrapping_add(ch)
                .wrapping_add(K256[i])
                .wrapping_add(w[i]);
            let s0 = v[0].rotate_right(2) ^ v[0].rotate_right(13) ^ v[0].rotate_right(22);
            let maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
            let t2 = s0.wrapping_add(maj);
            v[7] = v[6];
            v[6] = v[5];
            v[5] = v[4];
            v[4] = v[3].wrapping_add(t1);
            v[3] = v[2];
            v[2] = v[1];
            v[1] = v[0];
            v[0] = t1.wrapping_add(t2);
        }
        for i in 0..8 {
            h[i] = h[i].wrapping_add(v[i]);
        }
    }
    h.iter().map(|x| format!("{x:08x}")).collect()
}

#[cfg(test)]
mod tests {
    use super::sha256_hex;

    #[test]
    fn known_vectors() {
        assert_eq!(
            sha256_hex(b"abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
        assert_eq!(
            sha256_hex(b""),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
        );
    }
}



