//! Compare spline continuity, approximation and joining with the pinned kernel.
use solidcore_ops::{curve, curve_fit, curve_knots, spline};
use solidcore_record::brep::Curve;
use std::io::{self, BufRead, Write};

fn record(c: &Curve) -> Vec<f64> {
    let mut out = Vec::new();
    match c {
        Curve::Spline { knots, points } => {
            out.push(points.len() as f64);
            out.push(knots.len() as f64);
            out.extend(knots);
            for p in points {
                out.extend(p);
                out.push(1.);
            }
        }
        Curve::RationalSpline { knots, homogeneous } => {
            out.push(homogeneous.len() as f64);
            out.push(knots.len() as f64);
            out.extend(knots);
            out.extend(homogeneous.iter().flatten());
        }
        _ => panic!("expected a spline"),
    }
    out
}

fn measure(mut f: impl FnMut() -> f64) -> (u128, f64) {
    let start = std::time::Instant::now();
    let sum = (0..8).map(|_| std::hint::black_box(f())).sum();
    (start.elapsed().as_nanos(), sum)
}

pub fn trial(timing: bool) {
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let text = line.unwrap();
        let mut read = text.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let [id, d, n, degree, tol, budget, mask] = std::array::from_fn(|_| read.next().unwrap());
        let (id, d, n, degree, mask) = (id as usize, d as usize, n as usize, degree as usize, mask as u8);

        let knots: Vec<_> = read.by_ref().take(n + d + 1).collect();
        let poles: Vec<[f64; 4]> = (0..n).map(|_| std::array::from_fn(|_| read.next().unwrap())).collect();
        let pts: Vec<[f64; 3]> = poles.iter().map(|p| [p[0], p[1], p[2]]).collect();
        let uv: Vec<_> = pts.iter().map(|p| [p[0], p[1]]).collect();
        let spatial = Curve::Spline { knots: knots.clone(), points: pts.clone() };
        let rational = Curve::RationalSpline { knots: knots.clone(),
            homogeneous: poles.iter().map(|[x, y, z, w]| [x * w, y * w, z * w, *w]).collect() };
        let planar = spline::spline(d, &knots, &uv).unwrap();
        let cubics: [[[f64; 3]; 4]; 3] = std::array::from_fn(|_| std::array::from_fn(|_| {
            std::array::from_fn(|_| read.next().unwrap())
        }));
        let loose: Vec<Vec<[f64; 2]>> = (0..6).map(|_| (0..4).map(|_| {
            std::array::from_fn(|_| read.next().unwrap())
        }).collect()).collect();

        let uniform = [0., 0., 0., 0., 1., 1., 1., 1.];
        let segment = |piece: [[f64; 3]; 4]| Curve::Spline {
            knots: uniform.to_vec(), points: piece.to_vec(),
        };
        let first = segment(cubics[0]);
        let second = segment(cubics[1]);
        let companion = spline::spline(3, &uniform, &cubics[0].map(|p| [p[0], p[1]])).unwrap();
        let near = [(0, cubics[0][0]), (2, [cubics[1][3][0], cubics[1][3][1] + 0.013, cubics[1][3][2]])];
        let dir = |i: usize, j: usize| std::array::from_fn(|k| pts[i][k] - pts[j][k]);
        let start = (mask & 1 != 0).then(|| dir(1, 0));
        let end = (mask & 2 != 0).then(|| dir(n - 1, n - 2));
        let fit = || curve_fit::rebuild_within(&spatial, degree, budget, start, end);

        if timing {
            let (a, x) = measure(|| spline::distance_bound(&planar, &companion).unwrap());
            let (b, y) = measure(|| curve_fit::fit_spline_bounds(&cubics, &near).unwrap().bulge);
            let (c, z) = measure(|| fit().unwrap().1);
            let (e, w) = measure(|| {
                let (result, _) = curve_knots::without_smooth_joints(&spatial, tol).unwrap();
                match result {
                    Curve::Spline { points, .. } => points.len() as f64,
                    _ => panic!()
                }
            });
            writeln!(out, "{id} {a} {b} {c} {e} {}", x + y + z + w).unwrap();
            continue;
        }

        let mut emit = |op: usize, values: Option<Vec<f64>>| {
            write!(out, "{id} {op}").unwrap();
            for x in values.unwrap_or_default() {
                write!(out, " {x}").unwrap();
            }
            writeln!(out).unwrap();
        };
        emit(0, curve_fit::curve_distance(&spatial, &first).ok().map(|x| vec![x]));
        emit(1, spline::distance_bound(&planar, &companion).ok().map(|x| vec![x]));
        for (op, c) in [(2, &spatial), (3, &rational)] {
            emit(op, curve_knots::without_smooth_joints(c, tol).ok().map(|(out, _)| record(&out)));
        }
        emit(4, spline::degree_reduced(&planar).map(|s| {
            let mut row = vec![spline::control(&s).len() as f64, spline::knots(&s).len() as f64];
            row.extend(spline::knots(&s));
            row.extend(spline::control(&s).into_iter().flatten());
            row
        }));
        emit(5, curve_knots::set_degree(&spatial, d + 1, 1.).ok().map(|(out, _)| record(&out)));
        emit(6, curve::join_curves(&first, &second, tol).ok().map(|c| record(&c)));
        emit(7, curve_fit::fit_spline_bounds(&cubics, &near).ok().map(|s| vec![s.deviation, s.bulge]));

        let chains = curve_knots::bezier_chains(&loose, tol);
        let mut row = vec![chains.len() as f64];
        for chain in chains {
            row.push(chain.len() as f64);
            for (i, back) in chain {
                row.extend([i as f64, u8::from(back) as f64]);
            }
        }
        emit(8, Some(row));
        emit(9, fit().ok().map(|(out, bound)| {
            let mut row = record(&out);
            row.push(bound);
            row
        }));
        emit(10, curve::join_curves(&rational, &first, tol).ok().map(|c| record(&c)));

        let flat = Curve::Spline {
            knots: vec![0., 0., 0., 0., 1. / 3., 1. / 3., 1. / 3., 2. / 3., 2. / 3., 2. / 3., 1., 1., 1., 1.],
            points: cubics.iter().enumerate()
                .flat_map(|(i, c)| c.iter().skip(usize::from(i > 0)))
                .map(|p| [p[0], p[1], 0.]).collect()
        };
        emit(11, curve_knots::without_smooth_joints(&flat, tol).ok().map(|(out, _)| record(&out)));
    }
}
