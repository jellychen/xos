//! Compile the pinned kernel-api numbering walk and emit a complete, order-sensitive transcript.
include!(env!("TS_TOPOLOGY_REFERENCE"));
use std::io::{self, BufRead, Write};
use std::time::Instant;

fn read(fields: &mut std::str::SplitWhitespace<'_>) -> HeldTopology {
    let mut get = || fields.next().unwrap().parse::<u64>().unwrap();
    let mut t = HeldTopology::default();
    for _ in 0..get() {
        let mut region = HeldRegion { void: get()!=0, shells: vec![] };
        for _ in 0..get() {
            region.shells.push(match get() {
                0 => HeldShell::Faces {
                    faces: (0..get()).map(|_| (get(), get()!=0)).collect(),
                    wires: (0..get()).map(|_| get()).collect(),
                },
                1 => HeldShell::Wire { edges: (0..get()).map(|_| get()).collect() },
                2 => HeldShell::Vertex { vertex: get() },
                _ => panic!("shell"),
            });
        }
        t.regions.push(region);
    }
    for _ in 0..get() {
        let mut face = HeldFace { id: get(), loops: vec![] };
        for _ in 0..get() {
            face.loops.push(match get() {
                0 => HeldLoop::Edges((0..get()).map(|_| (get(), get()!=0)).collect()),
                1 => HeldLoop::Vertex(get()),
                _ => panic!("loop"),
            });
        }
        t.faces.push(face);
    }
    for _ in 0..get() {
        t.edges.push(HeldEdge { id: get(), vertices: [get(),get()] });
    }
    assert!(fields.next().is_none());
    t
}

fn emit(out: &mut Vec<u64>, result: Result<(Topology, Numbering), TopologyError>) {
    let (t,n) = match result {
        Ok(ok) => ok,
        Err(TopologyError(s)) => {
            out.push(if s.contains("listed twice") {
                if s.contains("face ") {1} else {2}
            } else if s.contains("a shell uses face") {3}
              else if s.contains("a face no shell") {4}
              else if s.contains("uses edge") {5}
              else if s.contains("an edge no loop") {6}
              else {panic!("{s}")});
            return;
        }
    };
    let view = BodyTopology::Held(&t);
    out.push(0);
    for (table, inverse) in [(&n.face_ids,&n.faces), (&n.edge_ids,&n.edges), (&n.vertex_ids,&n.vertices)] {
        out.push(table.len() as u64);
        for (i,id) in table.iter().enumerate() {
            assert_eq!(inverse[id] as usize,i);
            out.push(*id);
        }
    }
    out.extend([view.material_region_count() as u64,view.face_shell_count() as u64,view.loop_places() as u64,
                view.shell_count() as u64]);
    for shell in &t.shell_members {
        match shell {
            TopoShell::Faces { faces,wires } => {
                out.extend([0,faces.len() as u64]);
                for &(id,forward) in faces { out.extend([id as u64, forward as u64]); }
                out.push(wires.len() as u64);
                out.extend(wires.iter().map(|&e| e as u64));
            },
            TopoShell::Wire { edges } => {
                out.extend([1,edges.len() as u64]);
                out.extend(edges.iter().map(|&e| e as u64));
            },
            TopoShell::Vertex { vertex } => out.extend([2,*vertex as u64]),
        }
    }
    out.push(t.regions.len() as u64);
    for r in &t.regions {
        out.extend([r.void as u64,r.shells.len() as u64]);
        out.extend(r.shells.iter().map(|&s| s as u64));
    }
    let open = view.open_face_shells();
    out.push(open.len() as u64);
    out.extend(open.iter().map(|&s| s as u64));
    for f in 0..view.face_count() {
        let loops = view.face_loops(f).unwrap();
        out.push(loops.len() as u64);
        let mut distinct = Vec::new();
        let mut neighbours = std::collections::BTreeSet::new();
        for ring in loops {
            match ring {
                TopoLoop::Vertex(v) => out.extend([1,v as u64]),
                TopoLoop::Edges(edges) => {
                    out.extend([0,edges.len() as u64]);
                    for (e,forward) in edges {
                        out.extend([e as u64,forward as u64]);
                        if !distinct.contains(&e) { distinct.push(e); }
                        neighbours.extend(view.edge_faces(e as usize));
                    }
                }
            }
        }
        neighbours.remove(&f);
        out.push(distinct.len() as u64);
        out.extend(distinct.iter().map(|&e| e as u64));
        out.push(neighbours.len() as u64);
        out.extend(neighbours.iter().map(|&v| v as u64));
    }
    for e in 0..view.edge_count() {
        out.extend(view.edge_vertices(e).unwrap().map(u64::from));
        let uses = view.edge_uses(e).unwrap();
        out.push(uses.len() as u64);
        for u in uses { out.extend([u.face as u64,u.r#loop as u64,u.position as u64]); }
        let faces = view.edge_faces(e);
        out.push(faces.len() as u64);
        out.extend(faces.iter().map(|&f| f as u64));
        if let Some(pair) = view.edge_face_pair(e) { out.extend(pair.map(u64::from)); }
    }
}

fn main() {
    let mut out = io::BufWriter::new(io::stdout().lock());
    let mut row = Vec::new();
    let mut ns = 0;
    for line in io::stdin().lock().lines() {
        let t = read(&mut line.unwrap().split_whitespace());
        let start = Instant::now();
        let result = canonical(&t);
        ns += start.elapsed().as_nanos();
        row.clear();
        emit(&mut row,result);
        for x in &row { write!(out,"{x} ").unwrap(); }
        writeln!(out).unwrap();
    }
    eprintln!("{ns}");
}
