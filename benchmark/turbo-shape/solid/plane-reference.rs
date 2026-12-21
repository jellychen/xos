//! Evaluate the original SolidCore sketch frame on the same weighted nets as SmPlane.

use solidcore_kernel::eval::{planar_tensor::PlanarTensor, Surface, SurfaceEval};
use std::io::{self, BufReader, BufWriter, Read, Write};

fn main() -> io::Result<()> {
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
        let _tolerances = [number()?, number()?];
        let mut homogeneous = vec![vec![[0.; 4]; m]; n];
        for j in 0..m {
            for column in &mut homogeneous {
                for value in &mut column[j] {
                    *value = number()?;
                }
            }
        }
        let surface = SurfaceEval::new(&Surface::RationalSpline {
            u_knots,
            v_knots,
            homogeneous,
        })
        .unwrap();
        let mut record = [0_f64; 10];
        if let Some(frame) = PlanarTensor::of(&surface, domain) {
            record[0] = 1.;
            for (dst, v) in record[1..].chunks_exact_mut(3).zip([frame.origin, frame.u, frame.v]) {
                dst.copy_from_slice(&[v.x, v.y, v.z]);
            }
        }
        for value in record {
            output.write_all(&value.to_le_bytes())?;
        }
    }
    output.flush()
}
