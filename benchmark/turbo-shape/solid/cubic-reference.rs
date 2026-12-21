//! Emits the original SolidCore partition in traversal order, including refused originals.
use solidcore_ops::curve::{cubic_pieces, CubicStanding};
use std::io::{self, Read, Write};

fn main() -> io::Result<()> {
    let mut data = Vec::new();
    io::stdin().read_to_end(&mut data)?;
    assert_eq!(data.len() % 96, 0);
    let mut output = io::BufWriter::new(io::stdout().lock());
    for row in data.chunks_exact(96) {
        let mut coords = row.chunks_exact(8).map(|x| f64::from_ne_bytes(x.try_into().unwrap()));
        let polygon = std::array::from_fn(|_| std::array::from_fn(|_| coords.next().unwrap()));
        let pieces = cubic_pieces(polygon).unwrap();
        output.write_all(&(pieces.len() as f64).to_ne_bytes())?;
        for piece in pieces {
            let code: f64 = match piece.standing {
                CubicStanding::Chord => 0.,
                CubicStanding::Curve => 1.,
                CubicStanding::Refused => 2.,
            };
            output.write_all(&code.to_ne_bytes())?;
            for x in piece.points.into_iter().flatten() {
                output.write_all(&x.to_ne_bytes())?;
            }
        }
    }
    output.flush()
}
