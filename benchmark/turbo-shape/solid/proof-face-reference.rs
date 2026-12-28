//! Calls the original SolidCore proof on fresh box records as kernel-solidcore does.
use solidcore_kernel::{
    kernel::Kernel,
    nurbs::{
        b_spline_surface::BSplineSurface,
        math::{CPoint, NOW},
        srf_basic::Surface as Nurb,
    },
    surface::{
        offset_definition::{sampled_sheet_surface, sheet_bound},
        surface::p2::Surface,
    },
};
use solidcore_ops::{blend_definition::FaceProof, body::make_box};
use std::io::{self, BufRead};

/// Constructs a net in the native six oriented U,V frames of make_box.
fn patch(face: usize, mode: usize, amplitude: f64, d: f64, base: bool) -> Nurb {
    let [u, v, n] = [
        [1, 0, 2],
        [0, 1, 2],
        [2, 1, 0],
        [1, 2, 0],
        [0, 2, 1],
        [2, 0, 1],
    ][face];
    let sign = if face % 2 == 0 { -1. } else { 1. };
    let split = mode == 6 && !base || mode == 7 && base;
    let count = if split { 6 } else { 3 };
    let rows = (0..=count)
        .map(|i| {
            (0..=3)
                .map(|j| {
                    let mut p = [0.; 3];
                    p[n] = if sign < 0. { 0. } else { 3. };
                    p[u] = i as f64 * 3. / count as f64;
                    p[v] = j as f64;
                    let mut w = NOW;
                    if base {
                        p[n] -= sign * d;
                        match mode {
                            1 | 6 | 7 => p[n] += amplitude,
                            2 => p[u] += amplitude,
                            3 if i == 1 && j == 2 => p[n] += amplitude,
                            4 => w = if i == 2 && j == 1 { 1. + amplitude } else { 1. },
                            8 => p[n] += 2. * sign * d,
                            9 => p[u] = 0.,
                            _ => (),
                        }
                    } else if mode == 5 && i == 1 && j == 2 {
                        p[n] += amplitude;
                    }
                    let f = if w == NOW { 1. } else { w };
                    CPoint::new(p[0] * f, p[1] * f, p[2] * f, w)
                })
                .collect()
        })
        .collect();
    let kv = vec![0., 0., 0., 0., 3., 3., 3., 3.];
    let ku = if split {
        vec![0., 0., 0., 0., 1.5, 1.5, 1.5, 3., 3., 3., 3.]
    } else {
        kv.clone()
    };
    Nurb::new(rows, 3, 3, ku, kv).unwrap()
}

/// Uses both fast and certified sessions. The numeric bound is independently requested.
fn run(id: usize, selector: usize) {
    let body = make_box([0.; 3], [3.; 3]).unwrap();
    let k = Kernel::default();
    let mut bounds = [f64::INFINITY; 6];
    for face in 0..6 {
        if face == 4 || id == 0 {
            continue;
        }
        let mode = (id + face) % 10;
        let d = if (id + face) % 2 == 0 { 1. } else { -1. };
        let amp = (id + 1) as f64 / 4096.;
        let b = amp * [4., 0.5, 0.01][(face + id / 3) % 3];
        let base = Surface::from(BSplineSurface::from_nurb(
            patch(face, mode, amp, d, true),
            false,
        ));
        let net = patch(face, mode, amp, d, false);
        bounds[face] = sheet_bound(&k, &base, &BSplineSurface::from_nurb(net.clone(), false), d)
            .unwrap_or(f64::INFINITY);
        let sheet = sampled_sheet_surface(net, base, d, b).unwrap();
        let mut state = body.kernel();
        let f = state.face_list()[face];
        state.face_mut(f).unwrap().surface = Some(sheet);
    }
    assert_eq!(
        body.unchecked_faces().unwrap(),
        if id == 0 { vec![] } else { vec![0, 1, 2, 3, 5] }
    );
    let filter: &[usize] = match selector {
        1 => &[],
        2 => &[5, 1, 5, usize::MAX, 0, 4],
        3 => &[4, 99],
        _ => &[3, 2],
    };
    let proofs = solidcore_ops::session::certifying(id % 2 == 0, || {
        body.prove_unchecked(if selector == 0 { None } else { Some(filter) })
    })
    .unwrap();
    print!("{id} {selector} {}", proofs.len());
    for (f, p) in proofs {
        let state = match p {
            FaceProof::Proved => 0,
            FaceProof::Rebounded => 1,
            FaceProof::NotProved => 2,
        };
        print!(" {f} {state} {}", bounds[f].to_bits());
    }
    println!();
}

fn main() {
    for row in io::stdin().lock().lines() {
        let parts: Vec<usize> = row
            .unwrap()
            .split_whitespace()
            .map(|s| s.parse().unwrap())
            .collect();
        run(parts[0], parts[1]);
    }
}
