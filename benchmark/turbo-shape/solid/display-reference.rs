//! Run the native planner or replay the exact cad_mesh data of a C++ display plan.
use cad_mesh::{DisplayPlan, FacePlan, plan::Surface};
use solidcore_ops::{make_box, make_cone, make_cylinder, make_sphere};
use solidcore_record::Vec3;
use solidcore_tess::{MeshTolerance, TessPlan};
use std::io::{self, BufRead, Read, Write};

struct Wire<'a>(&'a [u8]);
impl Wire<'_> {
    fn word(&mut self) -> u64 {
        let mut data = [0u8; 8];
        self.0.read_exact(&mut data).unwrap();
        u64::from_le_bytes(data)
    }
    fn count(&mut self) -> usize {
        usize::try_from(self.word()).unwrap()
    }
    fn num(&mut self) -> f64 {
        f64::from_bits(self.word())
    }
    fn point(&mut self) -> Vec3 {
        Vec3::new(self.num(), self.num(), self.num())
    }
    fn list(&mut self) -> Vec<f64> {
        (0..self.count()).map(|_| self.num()).collect()
    }
    fn surface(&mut self) -> Surface {
        match self.word() {
            0 => Surface::Plane {
                origin: self.point(),
                du: self.point(),
                dv: self.point(),
            },
            1 => {
                let degree = [self.count(), self.count()];
                let knots = [self.list(), self.list()];
                let count = std::array::from_fn(|i| knots[i].len() - degree[i] - 1);
                let closed = [self.word() != 0, self.word() != 0];
                let ctrl = (0..count[0] * count[1])
                    .map(|_| std::array::from_fn(|_| self.num()))
                    .collect();
                Surface::Nurbs {
                    degree,
                    knots,
                    count,
                    ctrl,
                    closed,
                }
            }
            _ => panic!("unexpected surface"),
        }
    }
    fn plan(&mut self) -> cad_mesh::TessPlan {
        let mut data = cad_mesh::TessPlan::default();
        for _ in 0..self.count() {
            data.surfaces.push(self.surface());
            data.faces.push(FacePlan {
                face: self.word() as u32,
                surface: Some(self.word() as u32),
                flip: self.word() != 0,
                uv: (0..self.count())
                    .map(|_| [self.num(), self.num()])
                    .collect(),
                fixed: (0..self.count()).map(|_| self.point()).collect(),
                triangles: (0..self.count())
                    .map(|_| std::array::from_fn(|_| self.word() as u32))
                    .collect(),
                ..FacePlan::default()
            });
        }
        for _ in 0..self.count() {
            data.edge_faces
                .push((0..self.count()).map(|_| self.word() as u32).collect());
            data.edges
                .push((0..self.count()).map(|_| self.point()).collect());
        }
        data
    }
}

fn emit(out: &mut impl Write, plan: &dyn DisplayPlan, mesh: cad_mesh::Mesh) {
    let mut word = |v: u64| out.write_all(&v.to_le_bytes()).unwrap();
    word(plan.surface_count() as u64);
    word(plan.vertex_count() as u64);
    word(
        plan.faces_with_triangles(plan.faces().len())
            .iter()
            .filter(|&&b| b)
            .count() as u64,
    );
    word(plan.faces().iter().map(|f| f.fixed.len() as u64).sum());
    word(mesh.positions.len() as u64);
    for (p, n) in mesh.positions.iter().zip(mesh.normals.iter()) {
        for v in [p.x, p.y, p.z, n.x, n.y, n.z] {
            word(v.to_bits());
        }
    }
    word(mesh.triangles.len() as u64);
    for (t, f) in mesh.triangles.iter().zip(mesh.tri_face.iter()) {
        for v in [t[0], t[1], t[2], *f] {
            word(v as u64);
        }
    }
    word(mesh.edges.len() as u64);
    for (edge, faces) in mesh.edges.iter().zip(mesh.edge_faces.iter()) {
        word(faces.len() as u64);
        for &f in faces {
            word(f as u64);
        }
        word(edge.len() as u64);
        for p in edge {
            for v in [p.x, p.y, p.z] {
                word(v.to_bits());
            }
        }
    }
}

fn main() {
    let mut out = io::BufWriter::new(io::stdout().lock());
    if std::env::args().nth(1).as_deref() == Some("--data") {
        let mut input = Vec::new();
        io::stdin().read_to_end(&mut input).unwrap();
        let mut r = Wire(&input);
        while !r.0.is_empty() {
            let data = r.plan();
            let (mesh, failed) = TessPlan::evaluate_data(&data);
            assert!(failed.is_empty(), "{failed:?}");
            emit(&mut out, &data, mesh);
        }
        return;
    }
    solidcore_ops::session::set_thread_fixes(
        solidcore::kernel::UpstreamFixes::NAMES.iter().copied(),
    )
    .unwrap();
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut fields = line.split_whitespace();
        let kind = fields.next().unwrap();
        let mut read = || f64::from_bits(fields.next().unwrap().parse().unwrap());
        let origin = [read(), read(), read()];
        let [r, b, h] = [read(), read(), read()];
        let chord = read();
        let angle = Some(read());
        let body = match kind {
            "B" => make_box(origin, [r, b, h]),
            "C" => make_cylinder(origin, r, h),
            "F" => make_cone(origin, r, b, h),
            "S" => make_sphere(origin, r),
            _ => panic!("not a native primitive"),
        }
        .unwrap();
        let (record, _) = body.to_record().unwrap();
        let (plan, stats) =
            solidcore_tess::plan(&record, &MeshTolerance { chord, angle }, 0.).unwrap();
        assert!(stats.unmeshed.is_empty());
        let (mesh, failed) = plan.evaluate();
        assert!(failed.is_empty());
        emit(&mut out, &plan, mesh);
    }
}
