//! Runs the fixed SolidCraft assembly, canonicalization and single-body history routines.

#![allow(dead_code, unused_imports)]

extern crate self as solidcraft_kernel_api;
extern crate self as solidcraft_kernel_services;

use assembly::{AUse, Assembly};
use assemble::Finish;
use history::*;
use solidcore_record::brep::{Brep, Curve, Curve2, Surface, envelope::Metadata};
use solidcore_record::native::{self, Saved, Runtime};
use solidcore_record::Vec3;
use std::path::Path;
use std::sync::Arc;

mod assembly;
mod assemble;
mod record;
pub mod forms;
pub mod brep {
    pub use crate::forms as form;
}
mod history {
    pub use solidcore_record::brep::history::*;
}
mod error {
    pub use crate::KernelError;
}
mod body {
    pub use crate::Body;
}

const BREP_COORDINATE_CEILING: &str = "non-finite or excessive coordinate";
type Result<T> = std::result::Result<T, KernelError>;

#[derive(Debug)]
pub enum KernelError {
    Failed(String),
    Invalid(String),
    CoordinateCeiling,
}

struct Kernel;

pub struct Body {
    data: Brep,
    history: Option<Arc<History>>,
    rounds: Option<()>,
}

impl Body {
    fn made(body: Body) -> Body { body }
    fn bare(data: Brep, _: Option<()>) -> Self {
        Self { data, history: None, rounds: None }
    }
    fn topology(&self) -> &Self { self }
    fn face_count(&self) -> usize { self.data.faces.len() }
    fn edge_count(&self) -> usize { self.data.edges.len() }
    fn edge_faces(&self, edge: usize) -> Vec<usize> { record::faces_of(&self.data.edges[edge]) }
}

include!("methods.rs");

fn segment(edge: u32, forward: bool) -> AUse {
    AUse { edge, forward, given: None }
}

fn edit(a: &mut Assembly, p: &mut Vec<FaceProv>, mode: usize) {
    match mode {
        1 => {
            for face in a.faces.iter_mut().flatten() {
                face.domain = None;
                for u in face.loops.iter_mut().flatten() {
                    u.given = None;
                }
            }
        }
        2 => {
            let f = a.faces[0].take().unwrap();
            a.face(f);
            p.rotate_left(1);
        }
        3 => {
            let mut f = a.faces[0].clone().unwrap();
            let r = &f.loops[0];
            let diagonal = a.line(a.ends(&r[0]).unwrap().0, a.ends(&r[2]).unwrap().0).unwrap();
            a.faces[0].as_mut().unwrap().loops[0] =
                vec![r[0].clone(), r[1].clone(), segment(diagonal, false)];
            f.loops[0] = vec![r[2].clone(), r[3].clone(), segment(diagonal, true)];
            a.face(f);
            p.push(FaceProv { origins: p[0].origins.clone(), change: Change::Modified });
        }
        4 => {
            let [x, y] = a.edges[0].vertices;
            let id = a.line(x, y).unwrap();
            a.piece(id, 0);
            for f in a.faces.iter_mut().flatten() {
                for u in &mut f.loops[0] {
                    if u.edge == 0 { *u = segment(id, u.forward); }
                }
            }
        }
        5 => {
            let f = a.faces[0].as_mut().unwrap();
            let Surface::Plane { v_axis, .. } = &mut f.surface else { panic!() };
            *v_axis = v_axis.map(|x| -x);
            f.natural_out = false;
            f.domain = None;
            for u in &mut f.loops[0] { u.given = None; }
        }
        6 | 12 => {
            for edge in &mut a.edges { edge.source = None; }
            if mode == 12 {
                use FaceOrigin::*;
                p[0] = FaceProv {
                    origins: vec![Face { operand: 0, face: 2 }, Face { operand: 0, face: 1 },
                                  Face { operand: 0, face: 1 }],
                    change: Change::Merged,
                };
                p[3] = FaceProv { origins: vec![Profile { segment: 4 }, Cap { end: true }],
                                  change: Change::Generated };
                p[4] = FaceProv { origins: vec![Offset { operand: 0, face: 1 },
                                               Edge { operand: 0, edge: 2 }],
                                  change: Change::Generated };
            }
        }
        7 => p[0].origins[0] = FaceOrigin::Face { operand: 0, face: 999 },
        8 => { p.pop(); }
        9 => a.faces[0] = None,
        10 => a.faces[0].as_mut().unwrap().loops[0][0].edge = 999,
        11 => {
            let extra = a.vertex(Vec3::new(100., 200., 300.)).unwrap();
            a.line(0, extra).unwrap();
            p.push(FaceProv { origins: vec![], change: Change::Generated });
            a.faces[0].as_mut().unwrap().domain = Some([[-1024., 1024.]; 2]);
        }
        13 => {
            for v in &mut a.vertices { v.point = v.point.map(|x| 2. * x); }
            for e in &mut a.edges {
                let Curve::Line { start, end } = &mut e.curve else { panic!() };
                *start = start.map(|x| 2. * x);
                *end = end.map(|x| 2. * x);
            }
            for f in a.faces.iter_mut().flatten() {
                let Surface::Plane { origin, u_axis, v_axis } = &mut f.surface else { panic!() };
                for item in [origin, u_axis, v_axis] { *item = item.map(|x| 2. * x); }
            }
        }
        14 => {
            let [x, y] = a.edges[0].vertices;
            let start = a.vertices[x as usize].point;
            let end = a.vertices[y as usize].point;
            let mid = a.vertex(Vec3::from(std::array::from_fn::<f64, 3, _>(
                |i| 0.5 * (start[i] + end[i])))).unwrap();
            let left = a.line(x, mid).unwrap();
            let right = a.line(mid, y).unwrap();
            a.piece(left, 0);
            a.piece(right, left);
            a.piece(right, 0);
            for f in a.faces.iter_mut().flatten() {
                let mut next = Vec::new();
                for u in f.loops[0].drain(..) {
                    if u.edge != 0 {
                        next.push(u);
                        continue;
                    }
                    let pair = if u.forward { [left, right] } else { [right, left] };
                    for id in pair { next.push(segment(id, u.forward)); }
                }
                f.loops[0] = next;
            }
        }
        _ => {}
    }
}

fn bits(x: f64) -> u64 {
    if x == 0. { 0 } else { x.to_bits() }
}

fn origins(values: &[FaceOrigin]) {
    use FaceOrigin::*;
    print!(" {}", values.len());
    for &o in values {
        let (k, id) = match o {
            Face { face, .. } => (0, face),
            Profile { segment } => (1, segment),
            Cap { end } => (2, end as usize),
            Edge { edge, .. } => (3, edge),
            Offset { face, .. } => (4, face),
        };
        print!(" {k} {id}");
    }
}

fn emit(assembly: &Assembly, body: &Body) {
    let finished = assembly.finish().unwrap();
    assert_eq!(finished.record, body.data);
    print!(" ok");
    for slot in finished.faces { print!(" {}", slot.map_or(-1, |n| n as i32)); }
    for id in finished.edges { print!(" {id}"); }
    for v in &body.data.vertices {
        for x in v.point { print!(" {}", bits(x)); }
        print!(" {}", bits(v.tolerance));
    }
    for e in &body.data.edges {
        print!(" {} {}", e.vertices[0], e.vertices[1]);
    }
    let detached = Assembly::from_record(&body.data).unwrap();
    for f in detached.faces.iter().flatten() {
        let d = f.domain.unwrap();
        print!(" {}", f.natural_out as u8);
        for x in [d[0][0], d[1][0], d[0][1], d[1][1]] { print!(" {}", bits(x)); }
        assert_eq!(f.loops.len(), 1);
        let ring = &f.loops[0];
        print!(" {}", ring.len());
        for u in ring {
            let Curve2::Spline { points, .. } = u.given.as_ref().unwrap() else { panic!() };
            let [x, y] = points[if u.forward { 0 } else { points.len() - 1 }];
            print!(" {} {} {} {}", u.edge, u.forward as u8, bits(x),
                   bits(if f.natural_out { y } else { -y }));
        }
    }
    print!(" {}", body.history.is_some() as u8);
    if let Some(history) = &body.history {
        for f in &history.faces {
            print!(" {}", f.change as u8);
            origins(&f.origins);
        }
        for e in &history.edges {
            print!(" {} {}", e.faces[0], e.faces[1]);
            let mut pieces = vec![];
            let mut sides: [&[FaceOrigin]; 2] = [&[], &[]];
            for o in &e.origins {
                match o {
                    EdgeOrigin::Edge { edge, .. } => pieces.push(*edge),
                    EdgeOrigin::Meet { a, b } => sides = [a.origins(), b.origins()],
                }
            }
            print!(" {}", pieces.len());
            for id in pieces { print!(" {id}"); }
            for side in sides { origins(side); }
        }
    }
    println!();
}

fn main() {
    let folder = std::env::args().nth(1).unwrap();
    let dir = Path::new(&folder);
    std::fs::create_dir_all(dir).unwrap();
    for i in 0..32 {
        let at = [(i % 7) as f64 - 3., (i % 13) as f64 - 6., (i % 11) as f64 - 5.];
        let size = [(i % 17 + 1) as f64 / 8., (i % 19 + 3) as f64 / 4., (i % 23 + 5) as f64 / 2.];
        let data = solidcore_ops::make_box(at, size).unwrap().to_record().unwrap().0;
        let bytes = native::encode(&Saved {
            solid: data.clone(),
            metadata: Metadata { version: 1, color: None, paint: None, boundaries: None,
                                 face_sources: None, history: None, preserve_boundaries: false },
            runtime: Runtime { size: 0., coarse_missing: None },
        }).unwrap();
        std::fs::write(dir.join(i.to_string()), bytes).unwrap();
        let source = Body::from_record(data).unwrap();
        for mode in 0..16 {
            let mut assembly = Assembly::from_record(&source.data).unwrap();
            let mut traces = (0..6).map(|face| FaceProv {
                origins: vec![FaceOrigin::Face { operand: 0, face }],
                change: Change::Kept,
            }).collect();
            edit(&mut assembly, &mut traces, mode);
            let from = (mode != 15).then_some((&source, traces));
            print!("{i} {mode}");
            match Kernel.assemble(&assembly, from) {
                Err(_) => println!(" rejected"),
                Ok(_) if mode == 9 => println!(" open"),
                Ok(body) => emit(&assembly, &body),
            }
        }
    }
}
