//! Measure SolidCore's native corner, controlled and spline builders on shared inputs.

use std::io::{self, BufRead};
use std::time::{Duration, Instant};

use solidcore_kernel::curve::curve::Curve as Edge;
use solidcore_kernel::math::{Point3, Vec3};
use solidcore_kernel::primitive::api_curves::create_line_segment;
use solidcore_ops::sweep::controlled::{sweep_controlled, ControlledSweep, Orientation, Piece, RailFit};
use solidcore_ops::sweep::{curve_sweep, Curve, SweepFrame};
use solidcore_sweep::sweep::cornered::cornered_sweep;
use solidcore_sweep::sweep::stations::{Laws, Path, Piece as Segment};

use super::{brep_mass_properties_default, edges, faces, is_manifold_solid, vertices, Kernel};

fn point(p: [f64; 3]) -> Point3 {
    Point3::new(p[0], p[1], p[2])
}

/// Independent conversion using mirrored endpoints and the three divided differences.
fn spline(fit: &[[f64; 3]]) -> Vec<Curve> {
    let blend = |a: [f64;3], b: [f64;3], w: f64| std::array::from_fn(|i| a[i]+b[i]*w);
    let sub = |a,b| blend(a,b,-1.);
    let step = |a,b| sub(a,b).iter().map(|x| x*x).sum::<f64>().sqrt().sqrt();
    let tangent = |a,b,c| {
        let h = step(a,b);
        let k = step(b,c);
        let mut d = blend([0.;3],sub(b,a),1./h);
        d = blend(d,sub(c,a),-1./(h+k));
        blend(d,sub(c,b),1./k)
    };
    let n = fit.len();
    let mut p = vec![blend(fit[0],sub(fit[0],fit[1]),1.)];
    p.extend_from_slice(fit);
    p.push(blend(fit[n-1],sub(fit[n-1],fit[n-2]),1.));
    p.windows(4).map(|s| {
        let h = step(s[1],s[2])/3.;
        let a = blend(s[1],tangent(s[0],s[1],s[2]),h);
        let b = blend(s[2],tangent(s[1],s[2],s[3]),-h);
        Curve::Nurbs {degree:3,points:[s[1],a,b,s[2]].iter().map(|p|[p[0],p[1],p[2],1.]).collect(),
                      knots:vec![0.,0.,0.,0.,1.,1.,1.,1.]}
    }).collect()
}

pub fn trial() {
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES.iter().copied(),
    ).unwrap();
    let mut elapsed=Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let line=line.unwrap();
        let mut fields=line.split_whitespace();
        let mut value=|| fields.next().unwrap().parse::<f64>().unwrap();
        let (id,kind,n)=(value() as usize,value() as usize,value() as usize);
        let (x,y,scale,twist)=(value(),value(),value(),value());
        let points:Vec<[f64;3]>=(0..n).map(|_|[value(),value(),value()]).collect();
        let mut profile=Vec::new();
        for f in if kind==1 { vec![1.,-0.5] } else { vec![1.] } {
            let (a,b)=(x*f,y*f64::abs(f));
            let ring=[[-a,-b,0.],[a,-b,0.],[a,b,0.],[-a,b,0.]];
            profile.extend((0..4).map(|i|Curve::Line{start:ring[i],end:ring[(i+1)%4]}));
        }
        if kind<=2 {
            let section:Vec<_>=profile.iter().map(|e| match *e {
                Curve::Line{start,end}=>Edge::from(create_line_segment(point(start),point(end)).unwrap()),
                _=>unreachable!(),
            }).collect();
            let path=Path{pieces:points.windows(2).map(|p|Segment::Line{a:point(p[0]),b:point(p[1])}).collect()};
            let laws=Laws{end_scale:scale,..Default::default()};
            let mut kernel=Kernel::default();
            let start=Instant::now();
            let built=cornered_sweep(&mut kernel,&section,Vec3::Z,&path,&laws);
            if id>0 {elapsed+=start.elapsed();}
            let Ok(mut body)=built else {println!("{id} refused");continue};
            if !is_manifold_solid(&body).unwrap_or(false) {println!("{id} nonmanifold");continue}
            let Ok(m)=brep_mass_properties_default(&kernel,&mut body,1e-9,1.,Vec3::new(0.,0.,0.)) else {
                println!("{id} mass");continue
            };
            println!("{id} {} {} {} {} {} {} {} {}",vertices(&body,None).unwrap().len(),
                     edges(&body,None).unwrap().len(),faces(&body,None).unwrap().len(),
                     m.properties.area,m.properties.volume,m.centroid.x,m.centroid.y,m.centroid.z);
            continue
        }
        let mut controls=ControlledSweep::default();
        if (5..=7).contains(&kind) {
            let height=points[n-1][2];
            if kind==7 {controls.rails.push(Curve::Line{start:[-x,0.,0.],end:[-x*scale,0.,height]});}
            controls.rails.push(Curve::Line{start:[x,0.,0.],end:[x*scale,0.,height]});
            if kind==6 {controls.rail_fit=RailFit::Stretch;}
        } else {
            controls.end_scale=scale;
            controls.twist=twist;
            if kind==8 {controls.orientation=Orientation::Direction([0.,1.,0.]);}
        }
        let path:Vec<_>=points.windows(2).map(|p|Piece::Line{a:p[0],b:p[1]}).collect();
        let start=Instant::now();
        let body=if kind>=9 {
            let frame=if kind==9 {SweepFrame::Translate} else {SweepFrame::Follow};
            curve_sweep(&profile,&spline(&points),frame,true,solidcore_ops::body::Contract::Closed).map(|x|x.0)
        } else {
            sweep_controlled(&profile,[0.,0.,1.],&path,&controls).map(|x|x.0)
        };
        if id>0 {elapsed+=start.elapsed();}
        let Ok(body)=body else {println!("{id} refused");continue};
        if !matches!(body.is_manifold_solid(),Ok(true)) {println!("{id} nonmanifold");continue}
        let Ok(m)=body.mass_properties(1e-9) else {println!("{id} mass");continue};
        let [f,e,v]=body.counts().unwrap();
        println!("{id} {v} {e} {f} {} {} {} {} {}",m.area,m.volume,m.centroid[0],m.centroid[1],m.centroid[2]);
    }
    eprintln!("point_ns {}",elapsed.as_nanos());
}
