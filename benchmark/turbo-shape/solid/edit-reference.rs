//! Replay C++ control-net edits through the original SolidCore operation on the same STEP bodies.
use solidcore_ops::continuity::ContinuityTolerances;
use solidcore_ops::surface_cvs::{edit_faces, face_net, EdgeKind, EditLimits, FaceRebuild};
use solidcore_step::{p21, topology};
use std::io::{self, BufRead, Read};

fn main() {
    let mut input = io::stdin().lock();
    let mut cases = 0;
    let mut elapsed = std::time::Duration::ZERO;
    let mut poles = 0;
    let mut edges = 0;
    let mut faces = 0;
    let mut angle: f64 = 0.;
    loop {
        let mut header = String::new();
        if input.read_line(&mut header).unwrap() == 0 {
            break;
        }
        let mut values = header.split_whitespace().map(|v| v.parse::<f64>().unwrap());
        let mut read = || values.next().unwrap();
        let mut bytes = vec![0; read() as usize];
        input.read_exact(&mut bytes).unwrap();
        let file = p21::parse(std::str::from_utf8(&bytes).unwrap()).unwrap();
        let parsed = topology::read_solids(&file);
        assert!(parsed.failures.is_empty(), "{:?}", parsed.failures);
        assert_eq!(parsed.solids.len(), 1);
        let body = &parsed.solids[0].brep;
        let count = read() as usize;
        let edits: Vec<_> = (0..count)
            .map(|_| FaceRebuild {
                face: read() as usize,
                degree: [read() as usize, read() as usize],
                spans: [read() as usize, read() as usize],
            })
            .collect();
        let keep = ContinuityTolerances {
            gap_mm: 1e-3,
            angle_rad: 1f64.to_radians(),
            curvature_per_mm: 1e-2,
            curvature_change_per_mm2: 1e-1,
            curvature_change_rate_per_mm3: 1.,
        };
        let start = std::time::Instant::now();
        let (result, report) = edit_faces(
            body,
            &edits,
            &EditLimits {
                tolerance: 1e-7,
                keep: Some(keep),
            },
        )
        .unwrap_or_else(|e| panic!("case {cases}: {e:?}"));
        elapsed += start.elapsed();
        assert!(solidcore_ops::Body::from_record(&result, false)
            .unwrap()
            .0
            .is_manifold_solid()
            .unwrap());
        assert_eq!(report.faces.len(), count);
        for face in report.faces {
            assert_eq!(face.face, read() as usize);
            assert_eq!(face.bound.to_bits(), read().to_bits(), "case {cases} bound");
            let net = face_net(&result, face.face).unwrap();
            for x in net
                .knots
                .into_iter()
                .flatten()
                .chain(net.points.iter().flatten().copied())
            {
                assert_eq!(x.to_bits(), read().to_bits(), "case {cases} control {x}");
            }
            poles += net.points.len();
            faces += 1;
        }
        assert_eq!(report.edges.len(), read() as usize);
        for e in report.edges {
            assert_eq!(e.edge, read() as usize);
            let kind = match e.kind {
                EdgeKind::Free => 0,
                EdgeKind::Seam => 1,
                EdgeKind::Inner => 2,
                EdgeKind::Followed => 3,
                EdgeKind::Held => 4,
            };
            assert_eq!(kind, read() as usize);
            assert_eq!(e.moved_at_most.to_bits(), read().to_bits());
            angle = angle.max((e.angle_after_deg.unwrap() - read()).abs());
            edges += 1;
        }
        assert!(values.next().is_none());
        cases += 1;
    }
    assert_eq!(cases, 192);
    assert!(angle < 1e-10);
    eprintln!("{}", elapsed.as_nanos());
    println!("cases={cases} faces={faces} poles={poles} edges={edges} max_angle_error_deg={angle}");
}
