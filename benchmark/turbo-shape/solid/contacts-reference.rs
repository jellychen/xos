//! Replay material parts and shared-boundary records through the pinned SolidCore implementation.
use solidcore_record::brep::*;
use std::io::{self, BufRead, Write};
use std::time::Instant;

mod parts_reference {
    include!("parts-reference.rs");
}

fn record(input: &str, parts: bool) -> (Brep, Vec<Vec<usize>>) {
    let mut fields = input.split_whitespace();
    let mut get = || fields.next().unwrap().parse::<u64>().unwrap();
    let mut b = Brep {
        version: VERSION, tolerance: 1e-7,
        regions: vec![], shells: vec![], faces: vec![], edges: vec![], vertices: vec![],
    };
    for _ in 0..get() {
        let mut region = Region { void: get() != 0, shells: vec![] };
        for _ in 0..get() {
            let shell = match get() {
                0 => Shell::Faces {
                    faces: (0..get()).map(|_| OrientedFace {
                        face: get() as u32, forward: get() != 0,
                    }).collect(),
                    wires: (0..get()).map(|_| get() as u32).collect(),
                },
                1 => Shell::Wire { edges: (0..get()).map(|_| get() as u32).collect() },
                2 => Shell::Vertex { vertex: get() as u32 },
                _ => panic!("shell"),
            };
            if parts {
                if let Some(i) = b.shells.iter().position(|s| *s == shell) {
                    region.shells.push(i as u32);
                    continue;
                }
            }
            region.shells.push(b.shells.len() as u32);
            b.shells.push(shell);
        }
        b.regions.push(region);
    }
    for i in 0..get() {
        assert_eq!(i, get());
        let mut loops = vec![];
        for _ in 0..get() {
            loops.push(match get() {
                0 => Loop::Edges { edges: (0..get()).map(|_| OrientedEdge {
                    edge: get() as u32, forward: get()!=0,
                    pcurve: Curve2::Spline {
                        knots: vec![0.,0.,1.,1.], points: vec![[0.,0.],[1.,1.]],
                    },
                }).collect() },
                1 => Loop::Vertex { vertex: get() as u32 },
                _ => panic!("loop"),
            });
        }
        b.faces.push(Face {
            surface: Surface::Plane {
                origin: [0.;3], u_axis: [1.,0.,0.], v_axis: [0.,1.,0.],
            },
            nurbs: None, domain: [[0.,1.];2], loops,
        });
    }
    let ends: Vec<_> = (0..get()).map(|i| {
        assert_eq!(i, get());
        [get() as u32, get() as u32]
    }).collect();
    if parts {
        for i in 0..get() {
            b.vertices.push(Vertex { point: [i as f64,0.,0.], tolerance: 1e-7 });
        }
        for vertices in ends {
            let start = b.vertices[vertices[0] as usize].point;
            let end = b.vertices[vertices[1] as usize].point;
            b.edges.push(Edge { vertices, interval: [0.,1.], curve: Curve::Line { start, end },
                nurbs: None, tolerance: 1e-7, uses: vec![] });
        }
        let groups = (0..get()).map(|_| (0..get()).map(|_| get() as usize).collect()).collect();
        assert!(fields.next().is_none());
        return (b, groups);
    }
    for _ in 0..get() {
        b.vertices.push(Vertex {
            point: std::array::from_fn(|_| f64::from_bits(get())), tolerance: 1e-7,
        });
    }
    for vertices in ends {
        let interval = [f64::from_bits(get()), f64::from_bits(get())];
        let start = b.vertices[vertices[0] as usize].point;
        let end = b.vertices[vertices[1] as usize].point;
        let curve = match get() {
            0 => Curve::Line { start, end },
            1 => Curve::Polyline { points: vec![start,end] },
            k => Curve::Circle {
                frame: Frame { origin: [0.;3], x_axis: [1.,0.,0.], y_axis: [0.,1.,0.] },
                radius: k as f64,
            },
        };
        let nurbs = match get() {
            0 => None,
            k => Some(Curve::RationalSpline {
                knots: vec![0.,0.,1.,1.],
                homogeneous: vec![[0.,0.,0.,1.],[1.,1.,1.,k as f64]],
            }),
        };
        b.edges.push(Edge { vertices, interval, curve, nurbs, tolerance: 1e-7, uses: vec![] });
    }
    assert!(fields.next().is_none());
    (b, vec![])
}

fn main() {
    let mut out = io::BufWriter::new(io::stdout().lock());
    let mut elapsed = 0;
    let mode = std::env::args().nth(1);
    let parts = mode.as_deref() == Some("--parts");
    for line in io::stdin().lock().lines() {
        let input = line.unwrap();
        if mode.as_deref() == Some("--compound") {
            parts_reference::compound(&mut out, &input);
            continue;
        }
        let (b, groups) = record(&input, parts);
        if parts {
            elapsed += parts_reference::run(&mut out, b, groups);
            continue;
        }
        let start = Instant::now();
        let contacts = b.region_contacts().unwrap();
        elapsed += start.elapsed().as_nanos();
        write!(out,"{}",contacts.len()).unwrap();
        for c in contacts {
            write!(out," {} {} {}",c.regions[0],c.regions[1],c.contact as u8).unwrap();
        }
        writeln!(out).unwrap();
    }
    eprintln!("{elapsed}");
}
