//! Streams the fixed SolidCore overflow-first implementation on ordered physical picks.
use solidcore::kernel::UpstreamFixes;
use solidcore_ops::blend::{BlendOptions, Turn, blend_ordered};
use solidcore_ops::{Blend, CheckLevel, Corners, make_box, session};
use std::io::{self, BufRead};

fn main() {
    session::set_thread_fixes(UpstreamFixes::NAMES.iter().copied()).unwrap();
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut fields = line.split_whitespace();
        let id = fields.next().unwrap();
        let mut number = || fields.next().unwrap().parse::<f64>().unwrap();
        let stock = make_box([0.; 3], [number(), number(), number()]).unwrap();
        let radius = number();
        let turn = [Turn::Mitre, Turn::Swept, Turn::Auto, Turn::MitreFirst][number() as usize];
        let (_, order) = stock.to_record().unwrap();
        let mut selected = Vec::new();
        for _ in 0..number() as usize {
            let target = [number(), number(), number()];
            let mut hits = (0..12).filter(|&edge| {
                stock
                    .edge_closest_point(&order, edge, target)
                    .unwrap()
                    .is_some_and(|hit| hit.distance < 1.0e-8)
            });
            selected.push(hits.next().unwrap());
            assert!(hits.next().is_none());
        }
        let options = BlendOptions {
            turn,
            ..BlendOptions::default()
        };
        let result = blend_ordered(
            &stock,
            &order,
            Blend::Round,
            &selected,
            &[radius],
            &[],
            Corners::Filled,
            options,
        );
        print!("{id}");
        if let Ok(made) = result {
            let valid = stock.check(CheckLevel::All).unwrap().is_valid();
            let [faces, edges, vertices] = stock.counts().unwrap();
            let area = stock.area(1.0e-9).unwrap();
            let volume = stock.volume(1.0e-9).unwrap();
            print!(" ok {valid} {vertices} {edges} {faces} {area} {volume} ");
            for flag in made.dropped {
                print!("{}", u8::from(flag));
            }
            let (record, _) = stock.to_record().unwrap();
            for vertex in record.vertices {
                let [x, y, z] = vertex.point;
                print!(" {x} {y} {z}");
            }
            println!();
        } else {
            println!(" refused");
        }
    }
}
