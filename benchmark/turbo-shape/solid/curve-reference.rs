//! Run each native curve operation through the pinned Rust implementation.

use solidcore_ops::{bspline::EvalCurve, curve as c, datum as d, fit_projection as f, spline as s};
use solidcore_record::{brep::{Brep, Curve, Edge, Frame, Vertex}, Vec2};
use std::io::{self, BufRead, Write};

fn xy(p: Vec2) -> [f64; 2] { [p.x, p.y] }

fn circle(v: d::Circle) -> Vec<f64> {
    [v.centre.to_vec(), v.axis.to_vec(), vec![v.radius]].concat()
}

fn along(v: d::Along) -> Vec<f64> { [v.point, v.tangent].concat() }

pub fn trial() {
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut values = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let [id, r, angle, minor, fraction, distance, rev, closed, limit, degree, count, t, lo, hi] =
            std::array::from_fn(|_| values.next().unwrap());
        let (n, degree, limit) = (count as usize, degree as usize, limit as usize);
        let (left, periodic) = (rev > 0., closed > 0.);
        let knots: Vec<_> = values.by_ref().take(n + degree + 1).collect();
        let weights: Vec<_> = values.by_ref().take(n).collect();
        let pts: Vec<[f64; 3]> = (0..n).map(|_| std::array::from_fn(|_| values.next().unwrap())).collect();
        let planar: Vec<_> = pts.iter().map(|p| [p[0],p[1]]).collect();
        let p: Vec<Vec2> = planar.iter().copied().map(Into::into).collect();
        let ctrl: Vec<_> = pts.iter().zip(&weights).map(|([x,y,z],w)| [x*w,y*w,z*w,*w]).collect();
        let curve = Curve::RationalSpline { knots: knots.clone(), homogeneous: ctrl.clone() };
        let eval = EvalCurve { degree, knots: knots.clone(), ctrl };
        let mut emit = |index: usize, row: Option<Vec<f64>>| {
            write!(out, "{} {index}", id as usize).unwrap();
            for value in row.unwrap_or_default() { write!(out, " {value}").unwrap(); }
            writeln!(out).unwrap();
        };
        emit(0, c::arc_length(&curve,Some([lo,hi])).ok().map(|x| vec![x]));
        emit(1, c::point_at_arc_length(&curve,Some([lo,hi]),left,distance).ok().map(|v| {
            [vec![v.parameter],v.point.to_vec(),v.tangent.unwrap_or_default().to_vec(),
             vec![u8::from(v.past_end) as f64]].concat()
        }));
        emit(2, c::length_and_midpoint(&curve,Some([lo,hi])).map(|(x,y)| [vec![x],y.to_vec()].concat()));
        let a = [3.,-2.,4.];
        let b = [3.+r,-2.,4.];
        let normal = [0.,0.,1.];
        let at = |u:f64| [3.+r*u.cos(),-2.+r*u.sin(),4.];
        emit(3, c::ellipse_length_in_plane(a,b,normal,minor).ok().map(|v| vec![v]));
        emit(4, c::arc_through([b,at(angle*0.43),at(angle)]).ok().and_then(|arc| {
            match arc {
                Curve::RationalSpline {knots, homogeneous} => {
                    let e = EvalCurve { degree: 2, knots, ctrl: homogeneous };
                    Some([0.,0.27,0.73,1.].into_iter().flat_map(|u| <[f64;3]>::from(e.eval(u).unwrap().0)).collect())
                },
                _ => None,
            }
        }));
        emit(5, eval.jet(t).map(|jet| [<[f64;3]>::from(jet.point),jet.tangent.into(),jet.second.into()].concat()));
        emit(6, Some([0., t, 1.].into_iter().flat_map(|u| <[f64;3]>::from(eval.eval(u).unwrap().0)).collect()));
        let ring = Curve::Circle {frame: Frame { origin:a,x_axis:[1.,0.,0.],y_axis:[0.,1.,0.] },radius:r};
        let line = Curve::Line {start:a,end:b};
        let end = at(angle);
        let edges = vec![
            Edge{curve:line.clone(),nurbs:None,interval:[0.,1.],vertices:[0,1],tolerance:1e-6,uses:vec![]},
            Edge{curve:ring.clone(),nurbs:None,interval:[0.,angle],vertices:[1,2],tolerance:1e-6,uses:vec![]}
        ];
        let body = Brep {version:1,tolerance:1e-6,regions:vec![],shells:vec![],faces:vec![],edges,
            vertices:[a,b,end].map(|point| Vertex{point,tolerance:1e-6}).to_vec()};
        emit(7,d::edge_line(&body,0).ok().map(|l| [l.origin,l.direction].concat()));
        emit(8,d::edge_circle(&body,1).ok().map(circle));
        emit(9,d::point_along_edge(&body,1,fraction).ok().map(along));
        emit(10,d::curve_circle(&ring).ok().map(circle));
        emit(11,d::point_along_curves(&[(line,[0.,1.]),(ring.clone(),[0.,angle])],fraction).ok().map(along));
        emit(12,d::point_along_curve(&ring,[0.,angle],1.).ok().map(along));
        emit(13,f::check_control(n,degree,&knots,&weights,limit).ok().map(|_| vec![1.]));
        emit(14,f::homogeneous_controls(&p,&weights).ok().map(|v| v.into_iter().flatten().collect()));
        let (k,w)=f::reversed_metadata(&knots,&weights);
        emit(15,Some([k,w].concat()));
        emit(16,f::check_periodic(&p).ok().map(|_| vec![1.]));
        emit(17,f::natural_spans(&p).ok().map(|v| v.into_iter().flat_map(|(a,b,c,d)| [a,b,c,d].map(xy).concat()).collect()));
        emit(18,f::fit_beziers(&p,periodic).ok().map(|v| v.into_iter().flatten().flat_map(xy).collect()));
        emit(19,f::fit_splines(&p,periodic,limit).ok().map(|v| v.into_iter().flat_map(|s| {
            [vec![s.points.len() as f64],s.knots,s.points.into_iter().flat_map(xy).collect()].concat()
        }).collect()));
        let spline=s::spline(degree,&knots,&planar).ok();
        emit(20,spline.as_ref().map(|_| vec![1.]));
        emit(21,spline.as_ref().map(|v| vec![s::degree(v) as f64]));
        emit(22,spline.as_ref().map(|v| s::knots(v).to_vec()));
        emit(23,spline.as_ref().map(|v| s::control(v).concat()));
        emit(24,spline.as_ref().and_then(|v| s::point(v,t,left).ok()).map(|v| v.to_vec()));
        emit(25,spline.as_ref().and_then(|v| s::derivatives(v,t,4,left).ok()).map(|v| v.concat()));
    }
}
