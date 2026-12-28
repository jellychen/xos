//! Native SolidCore oracle for hatch.py. Only the transport and timing live here.
use solidcore_ops::profile::{clip_line_family, dot_region, Mark};
use solidcore_record::profile::line_family::LineFamily;
use solidcore_record::{Loop2, Region2, Seg2, Vec2};
use std::io::{self, BufRead, Write};
use std::str::SplitWhitespace;
use std::time::{Duration, Instant};

fn count(s: &mut SplitWhitespace<'_>) -> usize {
    s.next().unwrap().parse().unwrap()
}

fn number(s: &mut SplitWhitespace<'_>) -> f64 {
    f64::from_bits(s.next().unwrap().parse().unwrap())
}

fn point(s: &mut SplitWhitespace<'_>) -> Vec2 {
    Vec2::new(number(s), number(s))
}

fn family(s: &mut SplitWhitespace<'_>) -> LineFamily {
    LineFamily {
        angle: number(s),
        origin: point(s),
        delta_x: number(s),
        delta_y: number(s),
        dashes: (0..count(s)).map(|_| number(s)).collect(),
    }
}

fn boundary(s: &mut SplitWhitespace<'_>) -> Loop2 {
    let segs = (0..count(s))
        .map(|_| match s.next().unwrap() {
            "L" => Seg2::Line {
                a: point(s),
                b: point(s),
            },
            "A" => Seg2::Arc {
                center: point(s),
                radius: number(s),
                start: number(s),
                sweep: number(s),
            },
            "C" => Seg2::Cubic {
                p0: point(s),
                p1: point(s),
                p2: point(s),
                p3: point(s),
            },
            "Q" => Seg2::Conic {
                a: point(s),
                apex: point(s),
                b: point(s),
                w: number(s),
            },
            _ => panic!("invalid segment tag"),
        })
        .collect();
    Loop2 { segs }
}

fn main() -> io::Result<()> {
    let mut out = io::BufWriter::new(io::stdout().lock());
    let mut elapsed = Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line = line?;
        let mut s = line.split_whitespace();
        write!(out, "{} ", count(&mut s))?;
        match s.next().unwrap() {
            "D" => {
                let at = point(&mut s);
                let width = number(&mut s);
                let start = Instant::now();
                let disk = dot_region(at, width);
                elapsed += start.elapsed();
                if let Some(region) = disk {
                    assert!(region.holes.is_empty() && region.outer.segs.len() == 2);
                    write!(out, "A")?;
                    for seg in region.outer.segs {
                        let Seg2::Arc {
                            center,
                            radius,
                            start,
                            sweep,
                        } = seg
                        else {
                            panic!("expected disk arc")
                        };
                        for x in [center.x, center.y, radius, start, sweep] {
                            write!(out, " {}", x.to_bits())?;
                        }
                    }
                } else {
                    write!(out, "N")?;
                }
            }
            "H" => {
                let families: Vec<_> = (0..count(&mut s)).map(|_| family(&mut s)).collect();
                let outer = boundary(&mut s);
                let holes = (0..count(&mut s)).map(|_| boundary(&mut s)).collect();
                let region = Region2 { outer, holes };
                let start = Instant::now();
                let marks = clip_line_family(&families, &region);
                elapsed += start.elapsed();
                match marks {
                    Err(err) => write!(out, "E {}", err.0)?,
                    Ok(marks) => {
                        write!(out, "M {}", marks.len())?;
                        for mark in marks {
                            match mark {
                                Mark::Line { a, b } => write!(
                                    out,
                                    " L {} {} {} {}",
                                    a.x.to_bits(),
                                    a.y.to_bits(),
                                    b.x.to_bits(),
                                    b.y.to_bits()
                                )?,
                                Mark::Dot { at } => {
                                    write!(out, " P {} {}", at.x.to_bits(), at.y.to_bits())?
                                }
                            }
                        }
                    }
                }
            }
            _ => panic!("unknown test"),
        }
        assert!(s.next().is_none());
        writeln!(out)?;
    }
    eprintln!("{}", elapsed.as_nanos());
    out.flush()
}
