//! Run SolidCraft's original run-on record query on bodies made by solidcore-ops.
use solidcore_ops::{make_box, make_cone, make_cylinder, make_sphere};
use solidcore_record::{Vec3, brep::*};
use solidcraft_geom::Aabb3;
use std::io::{self, BufRead};

struct Body(Brep);

impl Body {
    fn is_mesh(&self) -> bool {
        false
    }
    fn kernel_record(&self) -> &Brep {
        &self.0
    }
}

mod original {
    include!(env!("TS_PROOF_RECORD"));
}

// The comparison uses only fields read by the native run-on query.
// The UV endpoint chords are transport fields and are never evaluated.
struct Wire<'a>(std::str::SplitWhitespace<'a>);

impl Wire<'_> {
    fn integer(&mut self) -> usize {
        self.0.next().unwrap().parse().unwrap()
    }
    fn scalar(&mut self) -> f64 {
        f64::from_bits(self.0.next().unwrap().parse().unwrap())
    }
    fn point<const N: usize>(&mut self) -> [f64; N] {
        std::array::from_fn(|_| self.scalar())
    }
    fn knots(&mut self) -> Vec<f64> {
        (0..self.integer()).map(|_| self.scalar()).collect()
    }
    fn support(&mut self) -> (Surface, Option<Surface>) {
        let kind = self.0.next().unwrap();
        if kind == "plane" {
            return (
                Surface::Plane {
                    origin: self.point(),
                    u_axis: self.point(),
                    v_axis: self.point(),
                },
                None,
            );
        }
        let analytic = if kind == "net" {
            None
        } else {
            let frame = Frame {
                origin: self.point(),
                x_axis: self.point(),
                y_axis: self.point(),
            };
            let radius = self.scalar();
            let half_angle = self.scalar();
            Some(match kind {
                "cylinder" => Surface::Cylinder { frame, radius },
                "cone" => Surface::Cone {
                    frame,
                    radius_at_origin: radius,
                    half_angle,
                },
                "sphere" => Surface::Sphere { frame, radius },
                _ => panic!("unknown support"),
            })
        };
        let u_knots = self.knots();
        let v_knots = self.knots();
        let (u, v) = (self.integer(), self.integer());
        let homogeneous = (0..u)
            .map(|_| (0..v).map(|_| self.point()).collect())
            .collect();
        let net = Surface::RationalSpline {
            u_knots,
            v_knots,
            homogeneous,
        };
        match analytic {
            Some(s) => (s, Some(net)),
            None => (net, None),
        }
    }

    fn body(&mut self) -> Body {
        let tolerance = self.scalar();
        let vertices: Vec<Vertex> = (0..self.integer())
            .map(|_| Vertex {
                point: self.point(),
                tolerance: self.scalar(),
            })
            .collect();
        let mut edges: Vec<Edge> = (0..self.integer())
            .map(|_| {
                let p = self.integer();
                let q = self.integer();
                let tolerance = self.scalar();
                let (curve, interval) = match self.0.next().unwrap() {
                    "line" => (
                        Curve::Line {
                            start: vertices[p].point,
                            end: vertices[q].point,
                        },
                        [0., 1.],
                    ),
                    "nurbs" => {
                        let knots = self.knots();
                        let count = self.integer();
                        let interval = [knots[knots.len() - count - 1], knots[count]];
                        let homogeneous = (0..count).map(|_| self.point()).collect();
                        (Curve::RationalSpline { knots, homogeneous }, interval)
                    }
                    _ => panic!("unknown edge"),
                };
                Edge {
                    curve,
                    nurbs: None,
                    interval,
                    vertices: [p as u32, q as u32],
                    tolerance,
                    uses: vec![],
                }
            })
            .collect();
        let faces: Vec<Face> = (0..self.integer())
            .map(|face| {
                let (surface, nurbs) = self.support();
                let loops = (0..self.integer())
                    .map(|l| {
                        let uses = (0..self.integer())
                            .map(|position| {
                                let e = self.integer();
                                let forward = self.integer() == 1;
                                let [lo, hi] = edges[e].interval;
                                let pcurve = Curve2::Spline {
                                    points: vec![self.point(), self.point()],
                                    knots: vec![lo, lo, hi, hi],
                                };
                                edges[e].uses.push(EdgeUseRef {
                                    face: face as u32,
                                    r#loop: l as u32,
                                    position: position as u32,
                                    upper: false,
                                });
                                OrientedEdge {
                                    edge: e as u32,
                                    forward,
                                    pcurve,
                                }
                            })
                            .collect();
                        Loop::Edges { edges: uses }
                    })
                    .collect();
                Face {
                    surface,
                    nurbs,
                    loops,
                    domain: [[0., 1.]; 2],
                }
            })
            .collect();
        assert!(edges.iter().all(|e| e.uses.len() == 2));
        let oriented = (0..faces.len())
            .map(|i| OrientedFace {
                face: i as u32,
                forward: true,
            })
            .collect();
        Body(Brep {
            version: VERSION,
            tolerance,
            vertices,
            edges,
            faces,
            regions: vec![Region {
                shells: vec![0],
                void: false,
            }],
            shells: vec![Shell::Faces {
                faces: oriented,
                wires: vec![],
            }],
        })
    }
}

fn main() {
    solidcore_ops::session::set_thread_fixes(
        solidcore::kernel::UpstreamFixes::NAMES.iter().copied(),
    )
    .unwrap();
    let mut current = None;
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut fields = line.split_whitespace();
        let op = fields.next().unwrap();
        if op == "R" {
            let mut record = Wire(fields);
            current = Some(record.body());
            assert!(record.0.next().is_none());
            continue;
        }
        let mut read = || f64::from_bits(fields.next().unwrap().parse().unwrap());
        if op == "Q" {
            let data: [f64; 16] = std::array::from_fn(|_| read());
            let v = |i: usize| Vec3::new(data[i], data[i + 1], data[i + 2]);
            let body: &Body = current.as_ref().unwrap();
            let clear = body.faces_clear_above_plane_in_box(
                v(0),
                v(3),
                data[6],
                data[7],
                Aabb3 {
                    min: v(8),
                    max: v(11),
                },
                data[14],
                data[15],
            );
            println!("{}", u8::from(clear));
        } else {
            let p = [read(), read(), read()];
            let size = [read(), read(), read()];
            let body = match op {
                "B" => make_box(p, size),
                "S" => make_sphere(p, size[0]),
                "C" => make_cylinder(p, size[0], size[2]),
                "F" => make_cone(p, size[0], size[1], size[2]),
                _ => panic!("unknown solid"),
            }
            .unwrap();
            let (record, _) = body.to_record().unwrap();
            if std::env::var_os("TS_PROOF_DETAILS").is_some() {
                eprintln!(
                    "{} {} {} {} {} {} {}",
                    op,
                    record.tolerance,
                    record.faces.len(),
                    record.edges.len(),
                    record.vertices.len(),
                    record.edges[0].tolerance,
                    record.vertices[0].tolerance
                );
                for face in &record.faces {
                    eprintln!(
                        "{:?} net: {}",
                        std::mem::discriminant(&face.surface),
                        face.nurbs.is_some()
                    );
                }
            }
            current = Some(Body(record));
        }
        assert!(fields.next().is_none());
    }
}
