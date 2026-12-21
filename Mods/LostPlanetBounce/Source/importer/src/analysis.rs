// Port of importer/beat_analysis.py (ViceBounce onset/tempo analysis version 4).

use crate::fft::{rfft_power, SIZE};

const TAU: f64 = std::f64::consts::TAU;

/// numpy log1p on float32 == rounded f64 log1p of the exact f32 value.
#[inline]
fn log1p_f32(x: f32) -> f32 {
    (x as f64).ln_1p() as f32
}

pub const HOP: usize = 64;

pub struct Analysis {
    pub bpm: f64,
    pub measured_median_bpm: Option<f64>,
    pub confidence: f64,
    pub tempo_coherence: Option<f64>,
    pub local_bpm_min: Option<f64>,
    pub local_bpm_max: Option<f64>,
    pub mode: &'static str,
    pub beats_ms: Vec<f64>,
}

fn window() -> &'static [f32; SIZE] {
    static W: std::sync::OnceLock<[f32; SIZE]> = std::sync::OnceLock::new();
    W.get_or_init(|| {
        let mut w = [0f32; SIZE];
        for n in 0..SIZE {
            let a = TAU * (n as f64) / ((SIZE - 1) as f64);
            w[n] = (0.5 - 0.5 * a.cos()) as f32;
        }
        w
    })
}

fn band_range(rate: f64, lo: f64, hi: f64) -> (usize, usize) {
    let mut a = usize::MAX;
    let mut b = 0usize;
    for k in 0..=SIZE / 2 {
        let f = (k as f64) * rate / (SIZE as f64);
        if f >= lo && f <= hi {
            if a == usize::MAX {
                a = k;
            }
            b = k;
        }
    }
    if a == usize::MAX {
        (0, 0)
    } else {
        (a, b)
    }
}

#[inline]
fn sum_band(power: &[f32], range: (usize, usize)) -> f32 {
    let mut s = 0f32;
    for k in range.0..=range.1 {
        s += power[k];
    }
    s
}

pub struct Energies {
    frames: usize,
    b35: Vec<f32>,
    b80: Vec<f32>,
    b200: Vec<f32>,
    b2k: Vec<f32>,
}

fn part(mono: &[f32], ranges: [(usize, usize); 4], lo: usize, hi: usize) -> (Vec<f32>, Vec<f32>, Vec<f32>, Vec<f32>) {
    let w = window();
    let mut a = Vec::with_capacity(hi - lo);
    let mut b = Vec::with_capacity(hi - lo);
    let mut c = Vec::with_capacity(hi - lo);
    let mut d = Vec::with_capacity(hi - lo);
    let mut power = [0f32; SIZE / 2 + 1];
    let mut buf = [0f32; SIZE];
    for f in lo..hi {
        let base = f * HOP;
        for i in 0..SIZE {
            buf[i] = mono[base + i] * w[i];
        }
        rfft_power(&buf, &mut power);
        a.push(sum_band(&power, ranges[0]));
        b.push(sum_band(&power, ranges[1]));
        c.push(sum_band(&power, ranges[2]));
        d.push(sum_band(&power, ranges[3]));
    }
    (a, b, c, d)
}

fn frame_energies(mono: &[f32], rate: f64, workers: usize) -> Option<Energies> {
    if mono.len() < SIZE * 4 {
        return None;
    }
    let ranges = [
        band_range(rate, 35.0, 200.0),
        band_range(rate, 80.0, 200.0),
        band_range(rate, 200.0, 3000.0),
        band_range(rate, 2000.0, 5000.0),
    ];
    let n = (mono.len() - SIZE) / HOP + 1;
    let workers = workers.clamp(1, 32);
    let chunk = n.div_ceil(workers);
    let spans: Vec<(usize, usize)> = (0..workers)
        .map(|t| (t * chunk, n.min(t * chunk + chunk)))
        .filter(|(a, b)| a < b)
        .collect();
    let parts: Vec<(Vec<f32>, Vec<f32>, Vec<f32>, Vec<f32>)> = if spans.len() > 1 {
        std::thread::scope(|s| {
            let mut handles = Vec::new();
            for &(lo, hi) in &spans {
                handles.push(
                    std::thread::Builder::new()
                        .stack_size(2 << 20)
                        .spawn_scoped(s, move || part(mono, ranges, lo, hi))
                        .unwrap(),
                );
            }
            handles.into_iter().map(|h| h.join().unwrap()).collect()
        })
    } else {
        vec![part(mono, ranges, 0, n)]
    };
    let mut e = Energies {
        frames: n,
        b35: Vec::with_capacity(n),
        b80: Vec::with_capacity(n),
        b200: Vec::with_capacity(n),
        b2k: Vec::with_capacity(n),
    };
    for (a, b, c, d) in parts {
        e.b35.extend(a);
        e.b80.extend(b);
        e.b200.extend(c);
        e.b2k.extend(d);
    }
    Some(e)
}

// numpy log1p runs in float32; the diff prepend is float64, so subtraction happens in f64.
fn onset_envelope(
    e: &Energies,
    rate: f64,
    main: &[f32],
    second: &[f32],
    weighted: bool,
) -> Option<(Vec<f64>, Vec<f64>)> {
    let n = e.frames;
    let mut x = vec![0f64; n];
    if weighted {
        for i in 0..n {
            let prev = if i == 0 { 0.0f32 } else { main[i - 1] };
            x[i] = (main[i] - prev).max(0.0) as f64;
        }
    } else {
        let mut p0 = 0f64;
        let mut p1 = 0f64;
        for i in 0..n {
            let l0 = log1p_f32(main[i]) as f64;
            let l1 = log1p_f32(second[i]) as f64;
            let r0 = (l0 - p0).max(0.0);
            let r1 = (l1 - p1).max(0.0);
            x[i] = r0 + 0.15 * r1;
            p0 = l0;
            p1 = l1;
        }
    }
    let mut envelope = vec![0f64; n];
    for i in 0..n {
        let l = if i == 0 { 0.0 } else { x[i - 1] };
        let r = if i + 1 < n { x[i + 1] } else { 0.0 };
        envelope[i] = 0.25 * l + 0.5 * x[i] + 0.25 * r;
    }
    let tmax = envelope.iter().cloned().fold(f64::MIN, f64::max);
    if tmax < 1e-5 {
        return None;
    }
    let times: Vec<f64> = (0..n)
        .map(|i| ((i * HOP) as f64 + (SIZE as f64) / 2.0) / rate)
        .collect();
    Some((envelope, times))
}

fn arange(start: f64, stop: f64, step: f64) -> Vec<f64> {
    let count = ((stop - start) / step).ceil();
    let count = if count < 0.0 { 0usize } else { count as usize };
    (0..count).map(|i| start + step * (i as f64)).collect()
}

fn pairwise_sum(v: &[f64]) -> f64 {
    if v.len() <= 128 {
        v.iter().fold(0.0f64, |a, b| a + b)
    } else {
        let mid = v.len() / 2;
        pairwise_sum(&v[..mid]) + pairwise_sum(&v[mid..])
    }
}

#[inline]
fn coherence_at(env: &[f64], t: &[f64], wsum: f64, bpm: f64) -> f64 {
    let mut re = 0f64;
    let mut im = 0f64;
    for i in 0..t.len() {
        let a = TAU * t[i] * bpm / 60.0;
        let (s, c) = a.sin_cos();
        re += env[i] * c;
        im += env[i] * s;
    }
    (re * re + im * im).sqrt() / wsum.max(1e-12)
}

fn fit_tempo(env: &[f64], times: &[f64], cands: &[f64], workers: usize) -> (f64, f64) {
    let emax = env.iter().cloned().fold(f64::MIN, f64::max);
    let thr = emax * 0.03;
    let start = match env.iter().position(|&v| v > thr) {
        Some(i) => times[i],
        None => times[0],
    };
    let mut t: Vec<f64> = Vec::new();
    let mut w: Vec<f64> = Vec::new();
    for i in 0..times.len() {
        if times[i] >= start && times[i] < start + 120.0 {
            t.push(times[i]);
            w.push(env[i]);
        }
    }
    let step = (t.len() / 20000).max(1);
    if step > 1 {
        t = t.into_iter().step_by(step).collect();
        w = w.into_iter().step_by(step).collect();
    }
    let wsum = pairwise_sum(&w);
    let mut scores = vec![0f64; cands.len()];
    if workers > 1 && cands.len() >= 64 && t.len() >= 2048 {
        let chunk = cands.len().div_ceil(workers.clamp(1, 32));
        let tref: &[f64] = &t;
        std::thread::scope(|s| {
            let mut rem = scores.as_mut_slice();
            let mut remc = cands;
            let mut handles = Vec::new();
            while !remc.is_empty() {
                let n = chunk.min(remc.len());
                let (slot, rest) = rem.split_at_mut(n);
                let (cb, rc) = remc.split_at(n);
                handles.push(
                    std::thread::Builder::new()
                        .stack_size(1 << 20)
                        .spawn_scoped(s, move || {
                            for (j, &bpm) in cb.iter().enumerate() {
                                slot[j] = coherence_at(env, tref, wsum, bpm);
                            }
                        })
                        .unwrap(),
                );
                rem = rest;
                remc = rc;
            }
            for h in handles {
                h.join().unwrap();
            }
        });
    } else {
        for (j, &bpm) in cands.iter().enumerate() {
            scores[j] = coherence_at(env, &t, wsum, bpm);
        }
    }
    let mut best = 0usize;
    for i in 1..scores.len() {
        if scores[i] > scores[best] {
            best = i;
        }
    }
    (cands[best], scores[best])
}

fn round4(x: f64) -> f64 {
    (x * 1e4).round_ties_even() / 1e4
}

fn median(v: &mut [f64]) -> f64 {
    v.sort_by(|a, b| a.partial_cmp(b).unwrap());
    let n = v.len();
    if n % 2 == 1 {
        v[n / 2]
    } else {
        0.5 * (v[n / 2 - 1] + v[n / 2])
    }
}

fn interp(x: f64, xs: &[f64], ys: &[f64]) -> f64 {
    if x <= xs[0] {
        return ys[0];
    }
    if x >= xs[xs.len() - 1] {
        return ys[ys.len() - 1];
    }
    let mut lo = 0usize;
    let mut hi = xs.len() - 1;
    while hi - lo > 1 {
        let mid = (lo + hi) / 2;
        if xs[mid] <= x {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    let frac = (x - xs[lo]) / (xs[hi] - xs[lo]);
    ys[lo] + (ys[hi] - ys[lo]) * frac
}

pub fn analyze(mono: &[f32], rate: f64, duration: f64, workers: usize) -> Result<Analysis, String> {
    let e = match frame_energies(mono, rate, workers) {
        Some(e) => e,
        None => return Err("Track is too short for beat analysis (minimum about 1 second).".into()),
    };
    let (mut env, times) = match onset_envelope(&e, rate, &e.b35, &e.b200, false) {
        Some(v) => v,
        None => {
            return Err(
                "No rhythmic signal found. Silent tracks are not imported automatically.".into(),
            )
        }
    };
    let coarse = fit_tempo(&env, &times, &arange(60.0, 200.01, 0.25), workers).0;
    let (mut bpm, mut coherence) =
        fit_tempo(&env, &times, &arange(coarse - 0.3, coarse + 0.301, 0.01), workers);
    if coherence < 0.45 {
        let fallbacks: [(&[f32], &[f32]); 2] = [(&e.b80, &e.b200), (&e.b2k, &e.b35)];
        for (main, second) in fallbacks {
            let alt = match onset_envelope(&e, rate, main, second, true) {
                Some(v) => v,
                None => continue,
            };
            let env2 = alt.0;
            let c2 = fit_tempo(&env2, &times, &arange(60.0, 200.01, 0.25), workers).0;
            let (b2, co2) = fit_tempo(&env2, &times, &arange(c2 - 0.3, c2 + 0.301, 0.01), workers);
            if co2 >= 0.55 && co2 >= coherence + 0.10 {
                bpm = b2;
                coherence = co2;
                env = env2;
                break;
            }
        }
    }

    if coherence >= 0.45 {
        let mut zr = 0f64;
        let mut zi = 0f64;
        for i in 0..times.len() {
            let a = TAU * times[i] * bpm / 60.0;
            let (s, c) = a.sin_cos();
            zr += env[i] * c;
            zi += env[i] * s;
        }
        let mut ang = zi.atan2(zr);
        ang %= TAU;
        if ang < 0.0 {
            ang += TAU;
        }
        let first = ang * (60.0 / bpm) / TAU;
        let period = 60.0 / bpm;
        let count = if duration <= first {
            0
        } else {
            ((duration - first) / period).ceil().max(0.0) as usize
        };
        let beats: Vec<f64> = (0..count).map(|i| first + period * (i as f64)).collect();
        if beats.len() < 2 {
            return Err("At least two beats must fit in the track.".into());
        }
        return Ok(Analysis {
            bpm: round4(bpm),
            measured_median_bpm: None,
            confidence: coherence,
            tempo_coherence: None,
            local_bpm_min: None,
            local_bpm_max: None,
            mode: "measured-grid",
            beats_ms: beats.iter().map(|b| b * 1000.0).collect(),
        });
    }

    // Tracked beats: local tempo around the global hypothesis, then a DP beat trace.
    let t0 = times[0];
    let tend = times[times.len() - 1] + 6.0;
    let centers = arange(t0, tend, 6.0);
    let nc = centers.len();
    let mut local = vec![0f64; nc];
    let chunk = nc.div_ceil(workers.clamp(1, 32));
    if workers > 1 && nc >= 8 {
        let envr: &[f64] = &env;
        let timesr: &[f64] = &times;
        let centersr: &[f64] = &centers;
        std::thread::scope(|s| {
            let mut rem = local.as_mut_slice();
            let mut handles = Vec::new();
            let mut i = 0usize;
            while i < nc {
                let n = chunk.min(nc - i);
                let (slot, rest) = rem.split_at_mut(n);
                handles.push(
                    std::thread::Builder::new()
                        .stack_size(1 << 20)
                        .spawn_scoped(s, move || {
                            for (k, &center) in centersr[i..i + n].iter().enumerate() {
                                slot[k] = local_tempo(envr, timesr, center, bpm, 1);
                            }
                        })
                        .unwrap(),
                );
                rem = rest;
                i += n;
            }
            for h in handles {
                h.join().unwrap();
            }
        });
    } else {
        for i in 0..nc {
            local[i] = local_tempo(&env, &times, centers[i], bpm, workers);
        }
    }

    let dt = (HOP as f64) / rate;
    let n = times.len();
    let normalized: Vec<f64> = {
        let mut sorted = env.clone();
        sorted.sort_by(|a, b| a.partial_cmp(b).unwrap());
        let pos = 0.95 * (n - 1) as f64;
        let lo = pos.floor() as usize;
        let hi = (lo + 1).min(n - 1);
        let frac = pos - lo as f64;
        let p95 = sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
        let scale = p95.max(1e-7);
        env.iter().map(|v| (v / scale).clamp(0.0, 3.0)).collect()
    };
    let mut score = vec![0f64; n];
    let mut previous = vec![-1i32; n];
    for i in 0..n {
        let period = 60.0 / interp(times[i], &centers, &local) / dt;
        let gmin = (period * 0.8) as usize;
        let gmin = if gmin < 1 { 1 } else { gmin };
        let gmax = (period * 1.2) as usize + 1;
        let emission = normalized[i] - 0.08;
        let mut found = false;
        let mut best_val = f64::MIN;
        let mut best_gap = 0usize;
        if gmin <= i && gmin <= gmax {
            for g in gmin..=gmax.min(i) {
                let v = score[i - g] - 24.0 * ((g as f64) / period).ln().powi(2);
                if v > best_val {
                    best_val = v;
                    best_gap = g;
                }
            }
            if best_val > 0.0 {
                score[i] = emission + best_val;
                previous[i] = (i - best_gap) as i32;
                found = true;
            }
        }
        if !found {
            score[i] = emission;
        }
    }
    let mut head = 0usize;
    for i in 1..n {
        if score[i] > score[head] {
            head = i;
        }
    }
    let mut indices: Vec<usize> = Vec::new();
    let mut idx = head as i64;
    while idx >= 0 {
        indices.push(idx as usize);
        idx = previous[idx as usize] as i64;
    }
    indices.reverse();
    if indices.len() < 3 {
        return Err(
            "Could not find a stable sequence of beats. Use --bpm and --offset-ms.".into(),
        );
    }
    let beats: Vec<f64> = indices.iter().map(|&i| times[i]).collect();
    let mut intervals: Vec<f64> = beats.windows(2).map(|w| w[1] - w[0]).collect();
    let measured = 60.0 / median(&mut intervals);
    let mean_norm = normalized
        .iter()
        .enumerate()
        .filter(|(i, _)| indices.binary_search(i).is_ok())
        .map(|(_, v)| *v)
        .sum::<f64>()
        / indices.len() as f64;
    let confidence = (mean_norm / 1.5).clamp(0.0, 1.0);
    let local_min = intervals.iter().map(|iv| 60.0 / iv).fold(f64::INFINITY, f64::min);
    let local_max = intervals.iter().map(|iv| 60.0 / iv).fold(f64::NEG_INFINITY, f64::max);
    Ok(Analysis {
        bpm: round4(bpm),
        measured_median_bpm: Some(measured),
        confidence,
        tempo_coherence: Some(coherence),
        local_bpm_min: Some(local_min),
        local_bpm_max: Some(local_max),
        mode: "tracked-beats",
        beats_ms: beats.iter().map(|b| round4(b * 1000.0)).collect(),
    })
}

fn local_tempo(env: &[f64], times: &[f64], center: f64, bpm: f64, workers: usize) -> f64 {
    let mut e = Vec::new();
    let mut t = Vec::new();
    for i in 0..times.len() {
        if times[i] >= center - 6.0 && times[i] <= center + 6.0 {
            t.push(times[i]);
            e.push(env[i]);
        }
    }
    if pairwise_sum(&e) < 1e-6 {
        return bpm;
    }
    let lo = 45.0f64.max(bpm * 0.72);
    let hi = 240.0f64.min(bpm * 1.3) + 0.25;
    let cands = arange(lo, hi, 0.25);
    fit_tempo(&e, &t, &cands, workers.min(1)).0
}


