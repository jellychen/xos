//! Replay the original SolidCore pipe operations with unrounded coordinates and indices.
use solidcore_ops::{form_cage::CageGeometry, form_pipe as pipe};
use solidcore_record::Vec3;
use std::io::{self, Read, Write};
use std::str::SplitWhitespace;

struct Input<'a>(SplitWhitespace<'a>);
impl Input<'_> {
    fn count(&mut self) -> usize {
        self.0.next().unwrap().parse().unwrap()
    }
    fn number(&mut self) -> f64 {
        self.0.next().unwrap().parse().unwrap()
    }
    fn point(&mut self) -> Vec3 {
        Vec3::new(self.number(), self.number(), self.number())
    }
    fn points(&mut self) -> Vec<Vec3> {
        (0..self.count()).map(|_| self.point()).collect()
    }
}

#[derive(Default)]
struct Record {
    values: Vec<f64>,
    ids: Vec<usize>,
}
impl Record {
    fn add(&mut self, p: Vec3) {
        self.values.extend([p.x, p.y, p.z]);
    }
    fn mesh(&mut self, cage: CageGeometry, rim: usize) {
        self.ids.extend([cage.points.len(), cage.faces.len(), rim]);
        for p in cage.points {
            self.add(p);
        }
        for face in cage.faces {
            assert_eq!(face.len(), 4);
            self.ids.extend(face);
        }
    }
    fn write(&self, ok: bool, out: &mut impl Write) {
        for n in [ok as usize, self.values.len(), self.ids.len()] {
            out.write_all(&(n as u64).to_ne_bytes()).unwrap();
        }
        for value in &self.values {
            out.write_all(&value.to_ne_bytes()).unwrap();
        }
        for &index in &self.ids {
            out.write_all(&(index as u64).to_ne_bytes()).unwrap();
        }
    }
}

fn run(op: &str, s: &mut Input, out: &mut Record) -> Option<()> {
    match op {
        "0" => {
            let paths: Vec<_> = (0..s.count()).map(|_| s.points()).collect();
            let views: Vec<_> = paths.iter().map(Vec::as_slice).collect();
            let network = pipe::prepare_network(&views).ok()?;
            out.ids.push(network.paths.len());
            for path in network.paths {
                out.ids.push(path.len());
                for p in path {
                    out.add(p);
                }
            }
            out.ids.push(network.nodes.len());
            for p in network.nodes {
                out.add(p);
            }
            for e in network.ends {
                out.ids.extend(e);
            }
        }
        "1" => {
            let average = s.count();
            let minimum = s.count();
            let paths: Vec<_> = (0..s.count())
                .map(|_| (s.count() != 0, s.points()))
                .collect();
            let views: Vec<_> = paths.iter().map(|(fw, p)| (p.as_slice(), *fw)).collect();
            for p in pipe::sample(&views, average, minimum).ok()? {
                out.add(p);
            }
        }
        "2" => {
            let chords: Vec<_> = (0..s.count())
                .map(|_| ([s.point(), s.point()], s.number()))
                .collect();
            out.values.push(pipe::clearance(&chords).ok()?);
        }
        "3" => {
            let a = s.number();
            let b = s.number();
            for p in pipe::trim(&s.points(), a, b).ok()? {
                out.add(p);
            }
        }
        "4" => out.add(pipe::outward_port(s.point(), s.count()).ok()?),
        "5" => {
            let radius = s.number();
            let density = s.count();
            let closed = s.count() != 0;
            let caps = [s.count() != 0, s.count() != 0];
            let tube = pipe::sweep(&s.points(), radius, density, closed, caps).ok()?;
            out.mesh(tube.cage, tube.ends[0].len());
            for p in tube.tangents {
                out.add(p);
            }
            for end in tube.ends {
                out.ids.extend(end);
            }
        }
        "6" => {
            let faces = s.count();
            let center = s.point();
            let density = s.count();
            let points = s.points();
            let ports: Vec<_> = (0..s.count())
                .map(|_| pipe::JunctionPort {
                    direction: s.point(),
                    radius: s.number(),
                    reverse: s.count() != 0,
                    ring: (0..s.count()).map(|_| s.count()).collect(),
                })
                .collect();
            out.mesh(
                pipe::append_junction(&points, faces, center, &ports, density).ok()?,
                0,
            );
        }
        _ => panic!("unknown pipe operation"),
    }
    Some(())
}
fn main() {
    let mut text = String::new();
    io::stdin().read_to_string(&mut text).unwrap();
    let mut s = Input(text.split_whitespace());
    let mut stream = io::BufWriter::new(io::stdout().lock());
    while let Some(op) = s.0.next() {
        let mut record = Record::default();
        let ok = run(op, &mut s, &mut record).is_some();
        record.write(ok, &mut stream);
    }
}
