//! Deterministic multi-plane imprints and an independent vertex-side oracle.
use solidcore_ops::split::{split_faces, Tool};
use solidcore_record::brep::Surface;
use std::time::{Duration, Instant};

fn main() {
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut elapsed = Duration::ZERO;
    for i in 0..1024usize {
        let size = [16.+(i%29) as f64,17.+(i%31) as f64,18.+(i%37) as f64];
        let first = 1.+(i%97) as f64/32.;
        let second = 8.+(i%103) as f64/32.;
        let axis = if i%2==0 {0} else {1};
        let a = Tool {
            surface: Surface::Plane {origin:[first,0.,0.],u_axis:[0.,1.,0.],v_axis:[0.,0.,1.]},
            domain: [[-64.,64.];2],
        };
        let b = Tool {
            surface: if axis==0 {
                Surface::Plane {origin:[second,0.,0.],u_axis:[0.,1.,0.],v_axis:[0.,0.,1.]}
            } else {
                Surface::Plane {origin:[0.,second,0.],u_axis:[0.,0.,1.],v_axis:[1.,0.,0.]}
            },
            domain: [[-64.,64.];2],
        };
        let tools=if i%4<2 {[a,b]} else {[b,a]};
        let body=solidcore_ops::make_box([0.;3],size).unwrap();
        let (_,order)=body.to_record().unwrap();
        let start=Instant::now();
        let (split,mut counts)=split_faces(&body,&order,&[5,2,0,3,1,4],&tools).unwrap().unwrap();
        elapsed+=start.elapsed();
        assert!(split.is_manifold_solid().unwrap());
        let mass=split.mass_properties(1e-9).unwrap();
        assert!((mass.volume-size.iter().product::<f64>()).abs()<1e-7);
        let [x,y,z]=size;
        assert!((mass.area-2.*(x*y+y*z+z*x)).abs()<1e-7);
        let (record,_)=split.to_record().unwrap();
        let mut pieces=vec![Vec::new();record.faces.len()];
        for e in &record.edges {
            for u in &e.uses {
                for v in e.vertices {
                    let p=record.vertices[v as usize].point;
                    pieces[u.face as usize].push(p.map(|x| (x*32.).round() as i64));
                }
            }
        }
        counts.sort();
        for p in &mut pieces {
            p.sort();
            p.dedup();
        }
        pieces.sort();
        print!("{} {} {}",i,record.vertices.len(),record.edges.len());
        for n in counts { print!(" {n}"); }
        for piece in pieces {
            print!(" |");
            for (j,d) in [(0,first),(axis,second)] {
                let side=piece.iter().map(|p|p[j] as f64-32.*d).find(|x|*x!=0.).unwrap();
                assert!(piece.iter().all(|p|(p[j] as f64-32.*d)*side>=0.));
                print!(" {}",u8::from(side>0.));
            }
            for [x,y,z] in piece {print!(" {x} {y} {z}");}
        }
        println!();
    }
    eprintln!("split_ns {}",elapsed.as_nanos());
}
