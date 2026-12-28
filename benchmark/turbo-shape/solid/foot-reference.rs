//! Compares the isolated weld body emitted by the pinned SolidCore implementation.
use solidcore::kernel::UpstreamFixes;
use solidcore_ops::boolean::boolean;
use solidcore_ops::sweep::{Curve, DraftCorner, extrude};
use solidcore_ops::{BooleanOp, CheckLevel, foot_blend_body, make_box, session};
use std::io::{self, BufRead};

fn main() {
    let supports = std::env::args().nth(1).as_deref() == Some("--supports");
    session::set_thread_fixes(UpstreamFixes::NAMES.iter().copied()).unwrap();
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut fields = line.split_whitespace();
        let id = fields.next().unwrap();
        let count = fields.next().unwrap().parse::<usize>().unwrap();
        let mut number = || fields.next().unwrap().parse::<f64>().unwrap();
        let pick = [number(), number(), number()];
        let legs = [number(), number()];
        let sagitta = number();
        let stock = if count == 0 {
            let plate = make_box([0.; 3], [20., 10., 2.]).unwrap();
            let wall = make_box([0.; 3], [2., 10., 12.]).unwrap();
            boolean(plate, wall, BooleanOp::Union).unwrap().unwrap()
        } else {
            let dir = [number(), number(), number()];
            let len = number();
            let ring: Vec<_> = (0..count).map(|_| [number(), number(), number()]).collect();
            let profile: Vec<_> = (0..count)
                .map(|i| Curve::Line {
                    start: ring[i],
                    end: ring[(i + 1) % count],
                })
                .collect();
            extrude(&profile, dir, len, 0., DraftCorner::Tangent, true).unwrap()
        };
        let (_, order) = stock.to_record().unwrap();
        let before = stock.volume(1.0e-9).unwrap();
        let edge = (0..stock.counts().unwrap()[1])
            .min_by(|&i, &j| {
                let distance = |e| {
                    stock
                        .edge_closest_point(&order, e, pick)
                        .unwrap()
                        .unwrap()
                        .distance
                };
                distance(i).total_cmp(&distance(j))
            })
            .unwrap();
        if supports {
            // Capture only the source use order, before solving or reading any result.
            let k = solidcore::kernel::Kernel::default();
            let source = stock.kernel();
            let e = order.edges[edge];
            let t = solidcore::topology::edge::interval(&source, e)
                .unwrap()
                .evaluate(0.5);
            print!("{id}");
            if let Ok(pair) = solidcore::blend::foot_blend::bead_pair(&k, &source, e, None, t) {
                for side in pair {
                    print!(" {} {} {}", side.into.x, side.into.y, side.into.z);
                }
            }
            println!();
            continue;
        }
        let result = foot_blend_body(&stock, &order, edge, legs, sagitta);
        assert_eq!(stock.volume(1.0e-9).unwrap(), before);
        print!("{id}");
        if let Ok(body) = result {
            let valid = body.check(CheckLevel::All).unwrap().is_valid();
            let [f, e, v] = body.counts().unwrap();
            let area = body.area(1.0e-9).unwrap();
            let volume = body.volume(1.0e-9).unwrap();
            print!(" ok {valid} {v} {e} {f} {area} {volume}");
            let (record, order) = body.to_record().unwrap();
            for vertex in record.vertices {
                let [x, y, z] = vertex.point;
                print!(" {x} {y} {z}");
            }
            for edge in 0..e {
                for [x, y, z] in body.edge_points(&order, edge, 3).unwrap() {
                    print!(" {x} {y} {z}");
                }
            }
            println!();
        } else {
            println!(" refused");
        }
    }
}
