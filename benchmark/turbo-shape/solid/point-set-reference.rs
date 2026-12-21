//! Evaluate the unchanged SolidCore point fit, simplifier and segment contact.

use solidcore_kernel::geom::{geom_utility::p2::best_fit_plane_to_points, polyline, segment_band};
use solidcore_kernel::{Vec2, Vec3};
use std::io::{self, BufReader, BufWriter, Read, Write};

fn main() -> io::Result<()> {
    let mut input = BufReader::new(io::stdin().lock());
    let mut output = BufWriter::new(io::stdout().lock());
    let mut header = [0_u8; 4];
    while input.read(&mut header[..1])? != 0 {
        input.read_exact(&mut header[1..])?;
        let n = u32::from_le_bytes(header) as usize;
        assert!(n <= 1_000_000);
        let mut number = || -> io::Result<f64> {
            let mut bytes = [0; 8];
            input.read_exact(&mut bytes)?;
            Ok(f64::from_le_bytes(bytes))
        };
        let mut data = [0.; 12];
        for item in &mut data {
            *item = number()?;
        }
        let mut points = Vec::with_capacity(n);
        for _ in 0..n {
            points.push(Vec3::new(number()?, number()?, number()?));
        }
        let raw = best_fit_plane_to_points(&points, data[0]).unwrap();
        let p = raw.point;
        let d = raw.normal;
        let pair = |i: usize| Vec2::new(data[i], data[i + 1]);
        let hit = segment_band::contact([pair(2), pair(4)], [pair(6), pair(8)], [data[10], data[11]]);
        let path = polyline::simplify(&points, data[0], data[1]);
        for value in [
            raw.set_type as u32 as f64, p.x, p.y, p.z, d.x, d.y, d.z,
            raw.max_plane_gap, raw.max_centroid_gap, u8::from(hit.is_some()) as f64,
            hit.map_or(0., |v| v.x), hit.map_or(0., |v| v.y), path.len() as f64,
        ] {
            output.write_all(&value.to_le_bytes())?;
        }
        for point in path {
            for value in point.to_array() {
                output.write_all(&value.to_le_bytes())?;
            }
        }
    }
    output.flush()
}
