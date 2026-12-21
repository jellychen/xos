//! Exercise the pinned operations without linking the production kernel to the reference.

use solidcore_kernel::{
    curve::from_parameters::from_parameters,
    intersect::api_intersectors::{curve_plane_section, PlaneSection},
    kernel::Kernel,
    query::curve::closest_point_to_ray,
    Point3,
};
use solidcore_ops::{conic_projection as pr, curve as c, fit_projection as f, label, point_identity,
                    prism, spline_projection, sweep};
use solidcore_record::{brep::{Curve, Frame}, Plane, Seg2, Vec2};
use std::io::{self, BufRead, Write};

fn xy(p: Vec2) -> [f64; 2] { [p.x, p.y] }
fn flag(p: bool) -> f64 { u8::from(p) as f64 }

fn hits(points: Vec<Vec2>) -> Vec<f64> {
    let mut row = vec![points.len() as f64];
    row.extend(points.into_iter().flat_map(xy));
    row
}

fn images(data: Vec<pr::Projection>) -> Vec<f64> {
    use pr::Projection::*;
    let mut row = vec![data.len() as f64];
    for image in data {
        match image {
            Point(p) => row.extend([0., p.x, p.y]),
            Line(a, b) => row.extend([1., a.x, a.y, b.x, b.y]),
            Spline { spline: s, degree, implicit } => {
                row.extend([2., degree as f64, flag(implicit), s.points.len() as f64,
                            s.knots.len() as f64, s.weights.len() as f64]);
                row.extend(s.knots);
                row.extend(s.weights);
                row.extend(s.points.into_iter().flat_map(xy));
            }
            Conic { a, apex: q, b, rho } => row.extend([3., a.x,a.y,q.x,q.y,b.x,b.y,rho]),
            Ellipse { center: p, major: q, minor } => row.extend([4., p.x,p.y,q.x,q.y,minor]),
            Segment(_) => panic!("unexpected segment"),
        }
    }
    row
}

fn measure(mut f: impl FnMut() -> f64) -> (u128, f64) {
    let mut sum = 0.;
    let start = std::time::Instant::now();
    for _ in 0..16 {
        sum += std::hint::black_box(f());
    }
    (start.elapsed().as_nanos(), sum)
}

pub fn trial(timing: bool) {
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let [id,n,d,lo,hi,x,y,cos,sin,angle,step,w,qx,qy] =
            std::array::from_fn(|_| input.next().unwrap());
        let (id,n,d) = (id as usize,n as usize,d as usize);
        let knots: Vec<_> = input.by_ref().take(n+d+1).collect();
        let weights: Vec<_> = input.by_ref().take(n).collect();
        let pts: Vec<[f64;3]> = (0..n).map(|_| std::array::from_fn(|_| input.next().unwrap())).collect();
        let p: Vec<Vec2> = pts.iter().map(|a| Vec2{x:a[0],y:a[1]}).collect();
        let q = Vec2{x:qx,y:qy};
        let ctrl = pts.iter().zip(&weights).map(|([x,y,z],s)| [x*s,y*s,z*s,*s]).collect();
        let curve = Curve::RationalSpline {knots:knots.clone(), homogeneous:ctrl};
        let source = Plane { origin:[0.,0.,0.].into(),x:[1.,0.,0.].into(),y:[0.,1.,0.].into() };
        let target = Plane { origin:[x,y,1.].into(),x:[1.,0.,0.].into(),y:[0.,cos,sin].into() };
        let ray = if id%7 == 0 {[0.,0.,0.]} else {[0.,0.,1.]};
        let periodic = id%3==0;
        let explicit = id%3==1;
        if timing {
            // Time the direct kernel queries on already constructed curves and intervals.
            let kernel = Kernel::default();
            let record = solidcore_convert::curve(&curve).unwrap();
            let cut = from_parameters(&kernel, &record, [lo, hi]).unwrap();
            let full = from_parameters(&kernel, &record, [0., 1.]).unwrap();
            let frame = solidcore_convert::plane(&source);
            let section = || curve_plane_section(&kernel, &cut.curve, &cut.interval, &frame).unwrap();
            let pick = || closest_point_to_ray(
                &kernel, &full.curve, &full.interval, Point3::new(qx, qy, x),
                Point3::new(0., 0., 1.), 1e-7,
            ).unwrap().unwrap();
            match (section(), c::plane_section(&curve, [lo, hi], &source).unwrap()) {
                (PlaneSection::InPlane, c::PlaneSection::InPlane) => (),
                (PlaneSection::Meets {points, in_plane}, c::PlaneSection::Meets {
                    points: xy, in_plane: parts,
                }) => {
                    assert_eq!(points.len(), xy.len());
                    assert_eq!(in_plane.len(), parts.len());
                    for (p, q) in points.iter().zip(xy) {
                        assert_eq!([p.x, p.y], [q.x, q.y]);
                    }
                    for (p, part) in in_plane.iter().zip(parts) {
                        assert_eq!([p.min(), p.max()], part.interval);
                    }
                }
                _ => panic!("native plane section changed"),
            }
            let hit = pick();
            let checked = c::closest_to_ray(&curve, [qx, qy, x], ray, 1e-7).unwrap().unwrap();
            assert_eq!(hit.parameter, checked.parameter);
            assert_eq!(hit.distance, checked.distance);
            assert_eq!([hit.point.x, hit.point.y, hit.point.z], checked.point);
            assert_eq!([hit.on_ray.x, hit.on_ray.y, hit.on_ray.z], checked.on_ray);
            let (native_cut, cut_sum) = measure(|| match section() {
                PlaneSection::InPlane => 1.,
                PlaneSection::Meets {points, in_plane} => (points.len()+in_plane.len()) as f64,
            });
            let (native_ray, ray_sum) = measure(|| pick().distance);
            let (a, u) = measure(|| match c::plane_section(&curve, [lo, hi], &source).unwrap() {
                c::PlaneSection::InPlane => 1.,
                c::PlaneSection::Meets {points, in_plane} => (points.len()+in_plane.len()) as f64,
            });
            let (b, v) = measure(|| c::closest_to_ray(&curve,[qx,qy,x],ray,1e-7)
                .unwrap().unwrap().distance);
            let (c, w) = measure(|| f::bspline_closest(&p,d as u8,periodic,
                explicit.then_some(knots.as_slice()),None,q).unwrap().signed_dist);
            assert_eq!((cut_sum, ray_sum), (u, v));
            writeln!(out, "{id} {a} {b} {c} {native_cut} {native_ray} {}", u+v+w).unwrap();
            continue;
        }
        let mut emit = |index:usize, row: Option<Vec<f64>>| {
            write!(out, "{id} {index}").unwrap();
            for value in row.unwrap_or_default() { write!(out, " {value}").unwrap(); }
            writeln!(out).unwrap();
        };
        let interval = [lo,hi];
        emit(0,c::plane_section(&curve,interval,&source).ok().map(|s| match s {
            c::PlaneSection::InPlane => vec![1.],
            c::PlaneSection::Meets {points,in_plane} => {
                let mut r = vec![0.];
                r.extend(hits(points));
                r.push(in_plane.len() as f64);
                for part in in_plane {
                    r.extend(part.interval);
                    for point in part.ends { r.extend(<[f64;3]>::from(point)); }
                }
                r
            }
        }));
        emit(1,c::plane_crossings(&curve,interval,&source).ok().map(hits));
        let line = Curve::Line{start:[qx,qy,-1.],end:[qx,qy,1.]};
        emit(2,c::piece_plane_crossings(&[(&curve,interval),(&line,[0.,1.]),(&line,[0.,1.])],&source).ok().map(hits));
        emit(3,c::closest_to_ray(&curve,[qx,qy,x],ray,1e-7).ok().flatten().map(|v|
            [vec![v.parameter],v.point.to_vec(),v.on_ray.to_vec(),vec![v.distance]].concat()));
        let mapped = pr::project_points(&source,&target,&p);
        emit(4,f::linear_image(&mapped,d,&knots,&weights,1e-11).ok().map(|v|
            v.map_or_else(||vec![0.],|[a,b]|vec![1.,a.x,a.y,b.x,b.y])));
        let cubic = Seg2::Cubic{p0:p[0],p1:p[1],p2:p[2],p3:p[3]};
        emit(5,Some(vec![f::seg_ctrl_aabb_dist2(&cubic,q)]));
        let moved: Vec<_> = p.iter().map(|v| Vec2{x:v.x+step,y:v.y-step}).collect();
        emit(6,point_identity::ordered_nearby_points(&p,&moved,1e-4,if id%9==0 {n-1} else {n*n}).ok().map(|v|vec![flag(v)]));
        emit(7,f::bspline_closest(&p,d as u8,periodic,explicit.then_some(knots.as_slice()),None,q).map(|v|{
            let mut row=vec![v.signed_dist,v.normal.x,v.normal.y,v.degree as f64,flag(v.analytic_grad_ok)];
            row.extend(v.cp_indices.iter().take(d+1).map(|i| *i as f64));
            row.extend(&v.basis[..=d]);
            row
        }));
        emit(8,prism::conic_ellipse(p[0],p[1],p[2],w).map(|v|
            vec![v.center.x,v.center.y,v.major.x,v.major.y,v.ratio,v.start,v.end]));
        let origin = [0.,0.,0.];
        let circle = Curve::Circle{frame:Frame{origin,x_axis:[1.,0.,0.],y_axis:[0.,1.,0.]},radius:2.};
        let arc = c::arc_about(origin,[0.,0.,1.],[2.,0.,0.],[0.,2.,0.]).unwrap();
        emit(9,label::curve_interval(&circle,Some(&arc),[step.abs(),1.-step.abs()]).map(|v|v.to_vec()));
        emit(10,sweep::zone_tolerance().ok().map(|v|vec![v]));
        let big = if id%2==0 {4096} else {4097};
        let net=Curve::Spline{knots:(0..big+2).map(|i|i as f64).collect(),points:vec![origin;big]};
        emit(11,Some(vec![flag(spline_projection::is_big_net(&net))]));
        let r = pr::plane_relation(&source,&target);
        emit(12,Some(vec![flag(r.parallel),flag(r.edge_on),flag(r.flip)]));
        emit(13,Some(hits(mapped)));
        let collapse = id%5!=0;
        let max = if id%31==0 {0.0001} else {1e9};
        emit(14,pr::project_control(&source,&target,&p,d,Some((&knots,&weights)),collapse,max).ok().map(images));
        let pieces = [[p[0],p[1],p[2],p[3]]];
        emit(15,pr::project_beziers(&source,&target,&pieces,collapse,max).ok().map(images));
        emit(16,pr::project_fit(&source,&target,&p,false,6,collapse,max).ok().map(images));
        let arcs=[Seg2::Arc{center:q,radius:2.,start:0.,sweep:angle}];
        emit(17,pr::project_arcs(&source,&target,&arcs,1e9).ok().flatten().map(images));
        let other = Curve::Line{start:[qx,-4.,0.],end:[qx,4.,0.]};
        let along = (id%4!=1).then_some([0.,0.,1.]);
        let spline = Curve::Spline { knots: vec![0.,0.,1.,1.], points: vec![[qx,-4.,0.],[qx,4.,0.]] };
        let intersect = |b| c::crossings(&curve,b,along,1e-7).ok().map(|hits| {
            let mut row = vec![hits.len() as f64];
            for h in hits {
                row.extend([h.a,h.b]);
                row.extend(h.on_a);
                row.extend(h.on_b);
            }
            row
        });
        emit(18, intersect(&other));
        emit(19, intersect(&spline));
    }
}
