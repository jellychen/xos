//! Read framed STEP documents in SolidCore, check manifoldness and re-encode the records.
use solidcore_step::{p21, topology, write};
use std::io::{self, BufRead, Read, Write};

fn main() {
    let mut input = io::stdin().lock();
    let mut output = io::BufWriter::new(io::stdout().lock());
    if std::env::args().nth(1).as_deref() == Some("--labels") {
        let mut text = String::new();
        input.read_to_string(&mut text).unwrap();
        write!(output, "{}", write::string(&text)).unwrap();
        return;
    }
    for _ in 0..256 {
        let mut size = String::new();
        input.read_line(&mut size).unwrap();
        let mut raw = vec![0; size.trim().parse().unwrap()];
        input.read_exact(&mut raw).unwrap();
        let data = p21::parse(std::str::from_utf8(&raw).unwrap()).unwrap();
        let result = topology::read_solids(&data);
        assert!(result.failures.is_empty());
        assert_eq!(result.solids.len(), 1);
        let record = &result.solids[0].brep;
        let (body, _) = solidcore_ops::Body::from_record(record, false).unwrap();
        assert!(body.is_manifold_solid().unwrap());
        assert_eq!((record.faces.len(), record.edges.len()), (6, 12));
        let mut writer = write::Writer::new();
        write::topology::brep(
            &mut write::GeomWriter::new(&mut writer),
            record,
            "SolidCraft",
        )
        .unwrap();
        let file = writer.file(
            "box.step",
            "AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_MIM_LF",
        );
        write!(output, "{}\n{}", file.len(), file).unwrap();
    }
}
