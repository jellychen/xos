//! Standalone SolidCore vertex chamfer planner on eight shared affine box corners.
use solidcore_kernel::math::Vec3;
use solidcore_local::vertex_chamfer::{Corner, CornerEdge, plan};
use std::io::{self, BufRead};

fn point(v: Vec3) {
    print!(" {} {} {}", v.x.to_bits(), v.y.to_bits(), v.z.to_bits());
}

fn main() {
    for row in io::stdin().lock().lines() {
        let row = row.unwrap();
        let mut values = row.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let read = || {
            Vec3::new(
                values.next().unwrap(),
                values.next().unwrap(),
                values.next().unwrap(),
            )
        };
        let vertices: Vec<_> = std::iter::repeat_with(read).take(8).collect();
        let distances = std::array::from_fn(|_| values.next().unwrap());
        let mut low = vertices[0];
        let mut high = low;
        for p in &vertices {
            low = Vec3::new(low.x.min(p.x), low.y.min(p.y), low.z.min(p.z));
            high = Vec3::new(high.x.max(p.x), high.y.max(p.y), high.z.max(p.z));
        }
        let delta = high - low;
        let reach = (delta.dot(delta).sqrt() * 1e-3).max(1e-6);
        let mut corners = Vec::new();
        for _ in 0..values.next().unwrap() as usize {
            let vertex = values.next().unwrap() as usize;
            let pick = Vec3::new(
                values.next().unwrap(),
                values.next().unwrap(),
                values.next().unwrap(),
            );
            let edges = [1, 2, 4]
                .into_iter()
                .map(|bit| {
                    let far = vertex ^ bit;
                    CornerEdge {
                        edge: vertex.min(far) * 8 + vertex.max(far),
                        far: Some(vertices[far]),
                    }
                })
                .collect();
            corners.push(Corner {
                vertex,
                pick,
                at: vertices[vertex],
                edges,
                distances,
            });
        }
        assert!(values.next().is_none());
        match plan(&corners, reach) {
            Ok(cuts) => {
                print!("{}", cuts.len());
                for c in cuts {
                    print!(" {}", c.vertex);
                    for edge in c.edges {
                        print!(" {edge}");
                    }
                    for p in c.points {
                        point(p);
                    }
                    for (n, d) in std::iter::once(c.plane).chain(c.tool) {
                        point(n);
                        print!(" {}", d.to_bits());
                    }
                    print!(" {} {}", c.volume.to_bits(), c.area.to_bits());
                }
                println!();
            }
            Err(_) => println!("0"),
        }
    }
}
