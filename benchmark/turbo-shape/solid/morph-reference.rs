//! Direct SolidCore morph fixture. Both references expose their natural UV frames.
use solidcore_ops::{
    Body, Contract, make_box,
    morph::{MorphMapMode, MorphOptions, MorphProjection, morph_by_surface_with},
};
use solidcore_record::brep::{Brep, Curve, Surface};
use std::io::{self, BufRead};

fn block(at: [f64; 3], size: [f64; 3]) -> Brep {
    make_box(at, size).unwrap().to_record().unwrap().0
}

fn face_index(part: &Brep, id: usize) -> usize {
    let (axis, sign) = match id {
        0 => (2, -1.),
        1 => (2, 1.),
        2 => (1, -1.),
        3 => (0, 1.),
        4 => (1, 1.),
        5 => (0, -1.),
        _ => return id,
    };
    let a = (axis + 1) % 3;
    let b = (axis + 2) % 3;
    part.faces
        .iter()
        .position(|f| match f.parameters() {
            Surface::Plane {
                u_axis: u,
                v_axis: v,
                ..
            } => u[a] * v[b] - u[b] * v[a] == sign,
            _ => false,
        })
        .expect("box support")
}

fn control(kind: usize, w: f64, h: f64, rise: f64) -> (Brep, usize) {
    if kind == 1 {
        let body = block([3., -5., -6.], [1., w, h]);
        let f = face_index(&body, 3);
        return (body, f);
    }
    let mut part = block([-5., -6., 3.], [w, h, 1.]);
    let index = face_index(&part, 1);
    if kind == 2 {
        let face = &mut part.faces[index];
        let points = (0..3)
            .map(|i| {
                (0..3)
                    .map(|j| {
                        [
                            -5. + 0.5 * w * i as f64,
                            -6. + 0.5 * h * j as f64,
                            4. + if i == 1 && j == 1 { rise } else { 0. },
                        ]
                    })
                    .collect()
            })
            .collect();
        face.surface = Surface::Spline {
            u_knots: vec![0., 0., 0., w, w, w],
            v_knots: vec![0., 0., 0., h, h, h],
            points,
        };
    }
    (part, if kind == 3 { 77 } else { index })
}

fn emit(part: Brep) {
    let Ok(volume) = Body::from_record(&part, true).and_then(|(body, _)| body.volume(1e-8)) else {
        println!("invalid");
        return;
    };
    print!(
        "ok {} {} {} {volume}",
        part.vertices.len(),
        part.edges.len(),
        part.faces.len()
    );
    for p in part.vertices.iter().map(|v| v.point) {
        for x in p {
            print!(" {x}");
        }
    }
    for edge in &part.edges {
        if let Curve::Spline { knots, points } = edge.parameters() {
            print!(" {} {}", points.len(), knots.len() - points.len() - 1);
            for point in points {
                for x in point {
                    print!(" {x}");
                }
            }
        } else {
            print!(" 0");
        }
    }
    for face in &part.faces {
        if let Surface::Spline {
            u_knots,
            v_knots,
            points,
        } = face.parameters()
        {
            let (u, v) = (points.len(), points[0].len());
            print!(
                " {u} {v} {} {}",
                u_knots.len() - u - 1,
                v_knots.len() - v - 1
            );
            for point in points.iter().flatten() {
                for x in point {
                    print!(" {x}");
                }
            }
        } else {
            print!(" 0");
        }
    }
    println!();
}

fn main() {
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut words = line.split_whitespace().map(|x| x.parse::<f64>().unwrap());
        let mut num = || words.next().unwrap();
        let kind = num() as usize;
        let (w, h, rise) = (num(), num(), num());
        let (x, y, z) = (num(), num(), num());
        let (scale, tolerance) = (num(), num());
        let flags = num() as u32;
        let d = [num(), num(), num()];
        let target = block([x, y, z], [2., 4., 2.]);
        let faces = words.map(|id| face_index(&target, id as usize)).collect();
        let base = block([-5., -6., -1.], [10., 12., 1.]);
        let (control, face) = if kind == 4 {
            (base.clone(), face_index(&base, 1))
        } else {
            control(kind, w, h, rise)
        };
        let options = MorphOptions {
            projection: if flags & 16 == 0 {
                MorphProjection::Normal
            } else {
                MorphProjection::Direction(d)
            },
            map_mode: if flags & 8 == 0 {
                MorphMapMode::NormalToNormal
            } else {
                MorphMapMode::Translate
            },
            scale,
            flip_u: flags & 1 != 0,
            flip_v: flags & 2 != 0,
            swap_uv: flags & 4 != 0,
            tolerance,
            faces: Some(faces),
        };
        match morph_by_surface_with(
            &target,
            &base,
            face_index(&base, 1),
            &control,
            face,
            &options,
            Contract::Closed,
        ) {
            Ok(body) => emit(body),
            Err(e) => println!("rejected {e:?}"),
        }
    }
}
