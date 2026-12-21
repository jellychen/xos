//! Drive the pinned planar geometry operations without changing their inputs.
use solidcore_ops::{constraint as frame, footprint, joint_turn, section_corners as bar, sketch_arc as arc};
use solidcore_record::{Loop2, Plane, Seg2, Vec2, Vec3};
use std::io::{self, BufRead, Write};
use std::time::Instant;

fn timed<T>(measure: bool, mut query: impl FnMut() -> T) -> (T, u128) {
    if !measure {
        return (query(), 0);
    }
    let start = Instant::now();
    for _ in 1..16 {
        std::hint::black_box(query());
    }
    let value = std::hint::black_box(query());
    (value, start.elapsed().as_nanos())
}

fn flag(b: bool) -> f64 {
    u8::from(b) as f64
}

pub fn trial(measure: bool) {
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut it = line.split_whitespace();
        let id = it.next().unwrap();
        let kind: u32 = it.next().unwrap().parse().unwrap();
        let mut number = || it.next().unwrap().parse::<f64>().unwrap();
        macro_rules! uv { () => { [number(), number()] } }
        macro_rules! point { () => { Vec3::new(number(), number(), number()) } }
        macro_rules! plane { () => { Plane {origin: point!(), x: point!(), y: point!()} } }
        macro_rules! chain { () => { (0..number() as usize).map(|_| uv!()).collect::<Vec<_>>() } }
        let mut ns = 0;
        let mut values = Vec::<Option<f64>>::new();
        let mut push = |v: Option<&[f64]>| {
            if let Some(fields) = v {
                values.extend(fields.iter().copied().map(Some));
            } else {
                values.push(None);
            }
        };
        macro_rules! emit { ($v:expr) => {push($v.as_ref().map(|x| &x[..]))} }
        match kind {
            0 => {
                let (a,b,t,h,u,c) = (uv!(),uv!(),uv!(),uv!(),uv!(),uv!());
                let (r,s,theta,tol,mode) = (number(),number(),number(),number(),number() as u32);
                emit!(arc::unit_between(a,b));
                emit!(arc::left_normal_between(a,b));
                emit!(arc::tangent_arc_centre(a,b,u).map(|([x,y],r)| [x,y,r]));
                emit!(arc::bisector_centre(a,b,h));
                push(Some(&[flag(arc::is_square_to_radius(c,a,u))]));
                push(Some(&[flag(arc::on_line(h,a,u,tol))]));
                emit!(arc::circumcentre(a,b,t));
                emit!(arc::three_point_circle(a,b,t).map(|([x,y],r,w)| [x,y,r,w]));
                emit!(arc::arc_third_point(a,b,h,(mode&1!=0).then_some(r),(mode&2!=0).then_some(theta)));
                push(Some(&[arc::distance(a,b)]));
                emit!(arc::left_side_along_line(a,b,t,h,tol).map(|v| [flag(v)]));
                emit!(arc::left_side_inside_circle(c,r,theta,t,s,tol).map(|v| [flag(v)]));
                emit!(arc::shorter_piece_middle(c,r,b,h));
                emit!(joint_turn::joint_turn([b[0]-a[0],b[1]-a[1]],u).ok().map(|v| [v]));
            }
            1 => {
                let (a,b,c,p,r,start) = (plane!(),plane!(),uv!(),uv!(),number(),number());
                for q in frame::circle_points(a.origin,a.x,a.y,r,start) {
                    push(Some(&[q.x,q.y,q.z]));
                }
                for q in frame::arc_circle_points(c,p,&a) {
                    push(Some(&[q.x,q.y,q.z]));
                }
                push(Some(&[flag(frame::same_plane(&a,&b))]));
                for q in [frame::plane_normal(&a),frame::plane_point(&a,Vec2::from(p))] {
                    push(Some(&[q.x,q.y,q.z]));
                }
            }
            2 => {
                let mut segs = Vec::new();
                for _ in 0..number() as usize {
                    segs.push(match number() as u32 {
                        0 => Seg2::Line{a:uv!().into(),b:uv!().into()},
                        1 => Seg2::Arc{center:uv!().into(),radius:number(),start:number(),sweep:number()},
                        2 => Seg2::Cubic{p0:uv!().into(),p1:uv!().into(),p2:uv!().into(),p3:uv!().into()},
                        3 => Seg2::Conic{a:uv!().into(),apex:uv!().into(),b:uv!().into(),w:number()},
                        _ => Seg2::Bezier{n:4,p:std::array::from_fn(|i| if i<5 {uv!().into()} else {Vec2::new(0.,0.)})},
                    });
                }
                let outline = Loop2{segs};
                for b in bar::inside_corner_arcs(&outline) {
                    push(Some(&[flag(b)]));
                }
                push(Some(&[flag(bar::is_open(&outline))]));
            }
            3 => {
                let (end,dir,most) = (point!(),point!(),number());
                let rect = std::array::from_fn(|_| point!());
                let sections: Vec<_> = (0..number() as usize).map(|_| std::array::from_fn(|_| point!())).collect();
                let rounds: Vec<_> = (0..number() as usize).map(|_| (point!(),point!(),number())).collect();
                emit!(bar::reach_through_box(end,dir,&sections,rect).map(|v| [v]));
                let (v,elapsed) = timed(measure,|| bar::reach_through_rounds(end,dir,&sections,&rounds,most));
                ns=elapsed;
                emit!(v.ok().map(|v| [v]));
            }
            4 => {
                let margin = number();
                let path = chain!();
                let mut regions = Vec::new();
                for _ in 0..number() as usize {
                    let mut region = Vec::new();
                    for _ in 0..number() as usize {
                        region.push(chain!());
                    }
                    regions.push(region);
                }
                let (v,elapsed) = timed(measure,|| footprint::path_runs_inside(&path,&regions,margin));
                ns=elapsed;
                push(Some(&[flag(v)]));
            }
            5 => {
                let tol=number();
                let lines: Vec<_> = (0..number() as usize).map(|_| [uv!(),uv!()]).collect();
                let (v,elapsed) = timed(measure,|| arc::lines_on_circle(&lines,tol));
                ns=elapsed;
                emit!(v.map(|([x,y],r)| [x,y,r]));
            }
            _ => panic!("invalid planar query"),
        }
        assert!(it.next().is_none());
        write!(out,"{id} {ns}").unwrap();
        for value in values {
            match value {
                Some(v) => write!(out," {v}").unwrap(),
                None => write!(out," x").unwrap(),
            }
        }
        writeln!(out).unwrap();
    }
}
