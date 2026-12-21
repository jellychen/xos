//! Run the unchanged SolidCore bounded solves and label test on binary fixtures.

use solidcore_kernel::error::SolidError;
use solidcore_kernel::eval::{label::form_turns, Frame, Surface};
use solidcore_kernel::geom::vector3d::Point3;
use solidcore_kernel::kernel::Kernel;
use solidcore_kernel::surface::face_evaluation::{nearest, nearest_from_middle};
use solidcore_kernel::surface::face_surface::face_surface;
use std::io::{self, BufReader, BufWriter, Read, Write};

fn main() -> io::Result<()> {
    let k = Kernel::default();
    let mut input = BufReader::new(io::stdin().lock());
    let mut output = BufWriter::new(io::stdout().lock());
    let mut header = [0_u8; 16];
    while input.read(&mut header[..1])? != 0 {
        input.read_exact(&mut header[1..])?;
        let [p, q, n, m] = std::array::from_fn(|i| {
            u32::from_le_bytes(header[4 * i..4 * i + 4].try_into().unwrap()) as usize
        });
        assert!(p > 0 && p < n && q > 0 && q < m && n <= 512 && m <= 512);
        let mut number = || -> io::Result<f64> {
            let mut bytes = [0; 8];
            input.read_exact(&mut bytes)?;
            Ok(f64::from_le_bytes(bytes))
        };
        let u_knots = (0..n + p + 1).map(|_| number()).collect::<io::Result<Vec<_>>>()?;
        let v_knots = (0..m + q + 1).map(|_| number()).collect::<io::Result<Vec<_>>>()?;
        let domain = [[u_knots[p], u_knots[n]], [v_knots[q], v_knots[m]]];
        let metadata = [number()?, number()?];
        let mut homogeneous = vec![vec![[0.; 4]; m]; n];
        for j in 0..m {
            for column in &mut homogeneous {
                for value in &mut column[j] {
                    *value = number()?;
                }
            }
        }
        let surface = Surface::RationalSpline {
            u_knots,
            v_knots,
            homogeneous,
        };
        let f = face_surface(&k, &surface, None, domain, &[]).unwrap();
        let turn = if metadata[0] < 0. {
            let label = Surface::Cylinder {
                frame: Frame {
                    origin: [0.; 3],
                    x_axis: [1., 0., 0.],
                    y_axis: [0., 1., 0.],
                },
                radius: metadata[1],
            };
            form_turns(&label, Some(&surface), domain).map_or(-1., |v| u8::from(v) as f64)
        } else {
            0.
        };
        for i in 0..8 {
            let point = Point3::new(number()?, number()?, number()?);
            let guess = [number()?, number()?];
            let result = if i < 4 {
                nearest_from_middle(&k, &f, point)
            } else {
                nearest(&k, &f, point, guess)
            };
            let mut record = [0.; 9];
            match result {
                Ok(hit) => {
                    record[1] = hit.steps as f64;
                    record[2..4].copy_from_slice(&hit.uv);
                    record[4..7].copy_from_slice(&[hit.point.x, hit.point.y, hit.point.z]);
                    record[7] = hit.distance;
                }
                Err(SolidError::Degenerate { .. }) => record[0] = 2.,
                Err(SolidError::NotConverged { .. }) => record[0] = 3.,
                Err(_) => record[0] = 4.,
            }
            record[8] = turn;
            for value in record {
                output.write_all(&value.to_le_bytes())?;
            }
        }
    }
    output.flush()
}
