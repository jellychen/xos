//! Read the C++ round-trip fixture through SolidCore's Part 21 and geometry readers.
use solidcore_step::p21;
use solidcore_step::read::{Reader, Units};
use std::env;
use std::fs::read_to_string;

fn close(actual: Option<[f64; 3]>, expected: [f64; 3]) {
    let point = actual.expect("undefined surface or curve");
    for (a, b) in point.into_iter().zip(expected) {
        assert!((a - b).abs() < 1.0e-12, "{point:?} vs {expected:?}");
    }
}

fn main() {
    let text = read_to_string(env::args().nth(1).expect("STEP output path")).unwrap();
    let data = p21::parse(&text).unwrap();
    assert!(data.duplicates.is_empty());
    let mut reader = Reader::new(&data, Units { len: 1.0, ang: 1.0 });
    let mut curves = Vec::new();
    let mut surfaces = Vec::new();
    for (&id, entity) in &data.entities {
        if entity.has("B_SPLINE_CURVE_WITH_KNOTS") {
            curves.push(reader.curve(id).unwrap());
        } else if entity.has("B_SPLINE_SURFACE_WITH_KNOTS") {
            surfaces.push(reader.surface(id).unwrap());
        }
    }
    assert_eq!((curves.len(), surfaces.len()), (2, 2));
    for i in 0..=64 {
        let t = f64::from(i) / 64.0;
        let a = curves[0].point(t).unwrap();
        assert!((a[0].hypot(a[1]) - 1.0).abs() < 1.0e-12 && a[2].abs() < 1.0e-12);
        close(curves[1].point(1.0 + 7.0 * t), [2.0 * t, 0.0, 0.0]);
        for j in 0..=64 {
            let v = f64::from(j) / 64.0;
            close(surfaces[0].point(4.0 * t - 2.0, v), [2.0 * t, 3.0 * v, t * v]);
            let w = 1.0 + 2.0 * t + v;
            close(
                surfaces[1].point(t, v),
                [2.0 * t * (3.0 + v) / w, 3.0 * v * (2.0 + 2.0 * t) / w, 4.0 * t * v / w],
            );
        }
    }
    println!("SolidCore STEP verified 2 curves and 2 surfaces at 8580 stations");
}
