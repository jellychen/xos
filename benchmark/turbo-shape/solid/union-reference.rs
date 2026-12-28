//! Emit SolidCore's unchanged planar union result, preserving vertex and triangle order.
use std::io::{self, Read};
use std::str::SplitWhitespace;

fn count(source: &mut SplitWhitespace<'_>) -> usize {
    source.next().expect("count").parse().unwrap()
}

fn main() {
    let mut data = String::new();
    io::stdin().read_to_string(&mut data).unwrap();
    let mut source = data.split_whitespace();
    while let Some(size) = source.next() {
        let mut regions = Vec::new();
        for _ in 0..size.parse::<usize>().unwrap() {
            let mut region = Vec::new();
            for _ in 0..count(&mut source) {
                let mut ring = Vec::new();
                for _ in 0..count(&mut source) {
                    let x = source.next().expect("X").parse().unwrap();
                    let y = source.next().expect("Y").parse().unwrap();
                    ring.push([x, y]);
                }
                region.push(ring);
            }
            regions.push(region);
        }
        if let Ok((points, triangles)) = solidcore_tess::triangulate_union(&regions) {
            print!("{} {}", points.len(), triangles.len());
            for [x, y] in points {
                print!(" {x} {y}");
            }
            for [a, b, c] in triangles {
                print!(" {a} {b} {c}");
            }
            println!();
        } else {
            println!("err");
        }
    }
}
