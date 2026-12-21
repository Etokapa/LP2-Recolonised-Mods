#![allow(clippy::needless_range_loop)]

pub const SIZE: usize = 1024;
const M: usize = SIZE / 2; // 512

struct Tables {
    rev: Vec<u16>,
    tw: Vec<(f32, f32)>, // e^(-2*pi*i*k/M), k in 0..M/2
}

fn tables() -> &'static Tables {
    static T: std::sync::OnceLock<Tables> = std::sync::OnceLock::new();
    T.get_or_init(|| {
        let mut rev = vec![0u16; M];
        for i in 0..M {
            let mut r = 0u16;
            for b in 0..9 {
                if i & (1 << b) != 0 {
                    r |= 1 << (8 - b);
                }
            }
            rev[i] = r;
        }
        let tw = (0..M / 2)
            .map(|k| {
                let a = -(std::f64::consts::TAU * k as f64 / M as f64) as f32;
                (a.cos(), a.sin())
            })
            .collect();
        Tables { rev, tw }
    })
}

/// In-place radix-2 Cooley-Tukey FFT of M=512 complex values.
fn fft(re: &mut [f32; M], im: &mut [f32; M]) {
    let t = tables();
    for i in 0..M {
        let j = t.rev[i] as usize;
        if j > i {
            re.swap(i, j);
            im.swap(i, j);
        }
    }
    let mut len = 2usize;
    while len <= M {
        let half = len >> 1;
        let stride = M / len;
        let mut s = 0usize;
        while s < M {
            for k in 0..half {
                let (wr, wi) = t.tw[k * stride];
                let ar = re[s + k];
                let ai = im[s + k];
                let br = re[s + k + half];
                let bi = im[s + k + half];
                let xr = br * wr - bi * wi;
                let xi = br * wi + bi * wr;
                re[s + k] = ar + xr;
                im[s + k] = ai + xi;
                re[s + k + half] = ar - xr;
                im[s + k + half] = ai - xi;
            }
            s += len;
        }
        len <<= 1;
    }
}

/// Real FFT: writes |X[k]|^2 for k = 0..=SIZE/2 (513 values) into `power`.
pub fn rfft_power(x: &[f32], power: &mut [f32]) {
    let mut re = [0f32; M];
    let mut im = [0f32; M];
    for n in 0..M {
        re[n] = x[2 * n];
        im[n] = x[2 * n + 1];
    }
    fft(&mut re, &mut im);
    for k in 0..=M {
        let kx = k & (M - 1);
        let kp = (M - k) & (M - 1);
        // A = (Z[k] + conj(Z[kp])) / 2, B = (Z[k] - conj(Z[kp])) / 2
        let ar = (re[kx] + re[kp]) * 0.5;
        let ai = (im[kx] - im[kp]) * 0.5;
        let br = (re[kx] - re[kp]) * 0.5;
        let bi = (im[kx] + im[kp]) * 0.5;
        // X[k] = A - i * e^(-pi*i*k/M) * B
        let a = -(std::f64::consts::PI * k as f64 / M as f64) as f32;
        let wr = a.cos();
        let wi = a.sin();
        let cr = br * wr - bi * wi;
        let ci = br * wi + bi * wr;
        let xr = ar + ci; // -i*(cr + i*ci) = ci - i*cr
        let xi = ai - cr;
        power[k] = xr * xr + xi * xi;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn complex_fft_matches_naive() {
        let mut re = [0f32; M];
        let mut im = [0f32; M];
        for n in 0..M {
            re[n] = ((n * 7) % 13) as f32 * 0.3 - 1.0;
            im[n] = ((n * 5) % 11) as f32 * 0.17;
        }
        let re0 = re.clone();
        let im0 = im.clone();
        fft(&mut re, &mut im);
        for k in [0usize, 1, 2, 7, 100, 255, 256, 300, 511] {
            let tau = std::f64::consts::TAU;
            let mut sr = 0f64;
            let mut si = 0f64;
            for n in 0..M {
                let a = -tau * k as f64 * n as f64 / M as f64;
                sr += re0[n] as f64 * a.cos() - im0[n] as f64 * a.sin();
                si += re0[n] as f64 * a.sin() + im0[n] as f64 * a.cos();
            }
            let dr = (re[k] as f64 - sr).abs();
            let di = (im[k] as f64 - si).abs();
            assert!(dr < 1e-2 && di < 1e-2, "k={k} got {} {} want {sr} {si}", re[k], im[k]);
        }
    }

    #[test]
    fn pure_tone_bins() {
        for k0 in [1usize, 100, 255, 256, 300, 500, 511] {
            let mut x = [0f32; SIZE];
            for n in 0..SIZE {
                x[n] = (std::f64::consts::TAU * k0 as f64 * n as f64 / SIZE as f64).cos() as f32;
            }
            let mut power = [0f32; M + 1];
            rfft_power(&x, &mut power);
            let at = (power[k0] as f64).sqrt();
            let mut worst_other = 0f64;
            for k in 0..=M {
                if k != k0 {
                    worst_other = worst_other.max((power[k] as f64).sqrt());
                }
            }
            assert!(
                (at - 512.0).abs() < 1.0 && worst_other < 1.0,
                "k0={k0}: got {at} at itself, {worst_other} as worst leak"
            );
        }
    }

    #[test]
    fn matches_naive_dft() {
        let mut x = [0f32; SIZE];
        for n in 0..SIZE {
            x[n] = ((n as f32) * 0.13).sin() * 0.7 + ((n as f32) * 0.031).cos() * 1.3
                + ((n as f64 * 12.9898).sin() as f32).sin() * 0.4;
        }
        let mut power = [0f32; M + 1];
        rfft_power(&x, &mut power);
        let mut worst = 0f64;
        let mut wk = 0usize;
        let mut wg = 0f64;
        let mut ww = 0f64;
        for k in 0..=M {
            let mut sr = 0f64;
            let mut si = 0f64;
            for n in 0..SIZE {
                let a = -std::f64::consts::TAU * k as f64 * n as f64 / SIZE as f64;
                sr += x[n] as f64 * a.cos();
                si += x[n] as f64 * a.sin();
            }
            let want_mag = (sr * sr + si * si).sqrt();
            let got_mag = (power[k] as f64).sqrt();
            let tol = 1e-2 + 2e-4 * want_mag;
            let e = (got_mag - want_mag).abs() / tol;
            if e > worst {
                worst = e;
                wk = k;
                wg = got_mag;
                ww = want_mag;
            }
        }
        assert!(worst <= 1.0, "worst k={wk} got={wg} want={ww} err={worst}");
    }
}
