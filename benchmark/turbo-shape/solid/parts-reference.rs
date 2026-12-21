// Test-only transcript of the pinned cad-values record and source indices.
use solidcore_record::brep::*;
use std::io::Write;
use std::time::Instant;

fn list(out: &mut impl Write, ids: &[u32]) {
    write!(out, "{} ", ids.len()).unwrap();
    for id in ids {
        write!(out, "{id} ").unwrap();
    }
}

fn emit(out: &mut impl Write, p: &part::Part, sources: Option<&[Vec<u64>;3]>) {
    for (i, ids) in [&p.faces, &p.edges, &p.vertices].iter().enumerate() {
        if let Some(input) = sources {
            write!(out, "{} ", ids.len()).unwrap();
            for id in *ids {
                write!(out, "{} ", input[i][*id as usize]).unwrap();
            }
        } else {
            list(out, ids);
        }
    }
    let b = &p.brep;
    write!(out, "{} ", b.shells.len()).unwrap();
    for s in &b.shells {
        match s {
            Shell::Faces { faces, wires } => {
                write!(out, "0 {} ", faces.len()).unwrap();
                for f in faces {
                    write!(out, "{} {} ", f.face, f.forward as u8).unwrap();
                }
                list(out, wires);
            }
            Shell::Wire { edges } => {
                write!(out, "1 ").unwrap();
                list(out, edges);
            }
            Shell::Vertex { vertex } => write!(out, "2 {vertex} ").unwrap(),
        }
    }
    write!(out, "{} ", b.regions.len()).unwrap();
    for r in &b.regions {
        write!(out, "{} ", r.void as u8).unwrap();
        list(out, &r.shells);
    }
    for f in &b.faces {
        write!(out, "{} ", f.loops.len()).unwrap();
        for ring in &f.loops {
            match ring {
                Loop::Edges { edges } => {
                    write!(out, "0 {} ", edges.len()).unwrap();
                    for e in edges {
                        write!(out, "{} {} ", e.edge, e.forward as u8).unwrap();
                    }
                }
                Loop::Vertex { vertex } => write!(out, "1 {vertex} ").unwrap(),
            }
        }
    }
    for e in &b.edges {
        write!(out, "{} {} {} ", e.vertices[0], e.vertices[1], e.uses.len()).unwrap();
        for u in &e.uses {
            write!(out, "{} {} {} ", u.face, u.r#loop, u.position).unwrap();
        }
    }
}

pub fn run(out: &mut impl Write, raw: Brep, groups: Vec<Vec<usize>>) -> u128 {
    // Valid inputs need the same initial numbering as the held topology. Malformed
    // fixtures exercise validation on the selected output, inside Brep::part itself.
    let b = raw.canonical().map(|p| p.brep).unwrap_or(raw);
    let start = Instant::now();
    let material = b.material_regions();
    let result: Option<Vec<_>> = groups.iter().map(|g| {
        let indices: Option<Vec<_>> = g.iter().map(|&i| material.get(i).copied()).collect();
        b.part(&indices?).ok()
    }).collect();
    let elapsed = start.elapsed().as_nanos();
    if let Some(parts) = result {
        write!(out, "{} ", parts.len()).unwrap();
        for p in parts {
            emit(out, &p, None);
        }
        writeln!(out).unwrap();
    } else {
        writeln!(out, "-1").unwrap();
    }
    elapsed
}

pub fn compound(out: &mut impl Write, row: &str) {
    let mut sources: [Vec<u64>;3] = Default::default();
    let records: Vec<_> = row.split('|').enumerate().map(|(i, entry)| {
        let item = super::record(entry, true).0.canonical().unwrap();
        for (dst, ids) in sources.iter_mut().zip([item.faces, item.edges, item.vertices]) {
            dst.extend(ids.into_iter().map(|id| ((i as u64) << 32) | id as u64));
        }
        item.brep
    }).collect();
    let inputs: Vec<_> = records.iter().collect();
    let result = part::compound(&inputs).unwrap();
    emit(out, &result, Some(&sources));
    writeln!(out).unwrap();
}
