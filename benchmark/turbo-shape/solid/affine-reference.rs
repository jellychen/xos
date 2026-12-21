//! Replay the pinned SolidCore affine and profile operations.
use solidcore_ops::{affine as map, line_split, prism, spline};
use solidcore_record::{Loop2, Region2, Seg2, Vec2};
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

        macro_rules! uv { () => { Vec2::new(number(),number()) } }
        macro_rules! point { () => { [number(),number(),number()] } }
        macro_rules! matrix { () => { std::array::from_fn(|_| std::array::from_fn(|_| number())) } }
        macro_rules! boundary { () => {{
            let segs=(0..number() as usize).map(|_| match number() as usize {
                0=>Seg2::Line{a:uv!(), b:uv!()},
                1=>Seg2::Arc{center:uv!(),radius:number(),start:number(),sweep:number()},
                2=>Seg2::Cubic{p0:uv!(),p1:uv!(),p2:uv!(),p3:uv!()},
                3=>Seg2::Conic{a:uv!(),apex:uv!(),b:uv!(),w:number()},
                _=>{let n=number() as u8;
                    let p=std::array::from_fn(|i|if i<=n as usize{uv!()}else{Vec2::new(0.,0.)});
                    Seg2::Bezier{n,p}
                }
            }).collect();
            Loop2{segs}
        }} }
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

        let turn=|([x,y,z],a):([f64;3],f64)| [x,y,z,a];
        let line=|([x,y,z],[a,b,c]):([f64;3],[f64;3])| [x,y,z,a,b,c];
        match kind {
            0=>{
                let (x,y,z,u,v,tol)=(point!(),point!(),point!(),number(),number(),number());
                push(Some(&map::canonical_axis_direction(x)));
                emit!(map::unit_axis_direction(x,tol));
                emit!(map::same_sense(x,y));
                emit!(map::signed_unit_angle(z,x,y).ok().map(|a|[a]));
                emit!(map::orthonormal_axes(x,y).ok().map(|[a,b]|line((a,b))));
                emit!(map::axis_squared_axes(x,y,tol).map(|[a,b]|line((a,b))));
                emit!(map::turn_between(x,y).map(turn));
                emit!(map::compose_turn(x,u,y,v).map(turn));
            }
            1=>{
                let (m,n,lo,hi,p,d,z,r)=(matrix!(),matrix!(),point!(),point!(),point!(),point!(),point!(),number());
                for a in [map::scaling(p,r),map::inverse(&m),map::inverse_unchecked(&m)] {
                    emit!(a.ok().map(|x|x.into_iter().flatten().collect::<Vec<_>>()));
                }
                push(Some(&[flag(map::is_rigid(&m,1e-9,1e-12))]));
                emit!(map::projection_motion(&m,&n,p,[1.,0.,0.],[0.,1.,0.]).map(|([[a,b],[c,d]],[e,f])|[a,b,c,d,e,f]));
                emit!(map::line_in_frame(&m,p,d).ok().map(line));
                emit!(map::placed_axis(&m,&n,p,d).ok().map(line));
                emit!(map::pivot_displacement(&m,p).ok());
                emit!(map::span_along(lo,hi,p,d).ok());
                emit!(map::extent_along(lo,hi,&m,d).ok().map(|x|[x]));
                emit!(map::along_own_axes(&m,d).ok().map(|x|[flag(x)]));
                emit!(map::square_plane_offset(&m,p,z,d).ok().flatten().map(|x|[x]));
            }
            2=>{
                let (n,b,t)=(number() as usize,number() as usize,number());
                let a=(0..n*(2*b+1)).map(|_|number()).collect::<Vec<_>>();
                let y=(0..n).map(|_|number()).collect::<Vec<_>>();
                let (x,elapsed)=timed(measure,||spline::solve_banded(n,b,&a,&y,t));
                ns=elapsed;
                emit!(x);
            }
            3=>{
                let (p,q,u,v,c,r,s,t)=(uv!(),uv!(),uv!(),uv!(),uv!(),number(),number(),number());
                let samples=(0..number() as usize).map(|_|uv!()).collect::<Vec<_>>();
                emit!(map::chord_coordinates(c,p.x,q.x).ok().map(|a|[a.x,a.y]));
                emit!(prism::counterclockwise_sweep(c,p,q).map(|x|[x]));
                let note=prism::note_beside((p,r),t);
                push(Some(&[flag(prism::same_circle((p,r),(u,s),t)),note.x,note.y]));
                let cuts=line_split::points_along_segment(p,q,&samples,t);
                push(Some(&[cuts.len() as f64]));
                push(Some(&cuts));
                if let Some(([a,b],split))=line_split::opposed_segment_splits([p,q],[u,v],&cuts,t){
                    push(Some(&[a.x,a.y,b.x,b.y]));
                    for k in split {emit!(k.map(|x|[x]));}
                } else {push(None);push(None);push(None);}
            }
            4=>{
                let (p,d,t,eps)=(uv!(),uv!(),number(),number());
                let region=Region2{outer:boundary!(),holes:Vec::new()};
                let (a,b)=(&region.outer,boundary!());
                let (x,y)=(&a.segs[0],&b.segs[0]);
                let q=prism::segment_point(x,t);
                push(Some(&[q.x,q.y,flag(prism::cubic_contains(x,y))]));
                emit!(prism::loop_area(a).ok().map(|v|[v.value,v.bound]));
                emit!(prism::loop_crosses_itself(a,eps).map(|v|[flag(v)]));
                emit!(prism::loop_circle(a).map(|(c,r)|[c.x,c.y,r]));
                emit!(prism::region_extent_along(&region,d,eps).map(|(l,h)|[l,h]));
                emit!(prism::loop_holds(a,p).map(|v|[flag(v)]));
                emit!(prism::segment_distance(x,p).map(|v|[v]));
                let hits=prism::segment_crossings(x,y);
                push(Some(&[hits.len() as f64]));
                for h in hits {push(Some(&[h.x,h.y]));}
                emit!(prism::loop_distance(a,&b,eps).map(|v|[v]));
                emit!(prism::loop_placement(a,&b,eps).map(|v|[v as u8 as f64]));
            }
            _=>panic!("unknown affine query")
        }
        assert!(it.next().is_none());
        write!(out,"{id} {ns} 0").unwrap();
        for value in values {
            match value {
                Some(v) => write!(out," {v}").unwrap(),
                None => write!(out," x").unwrap(),
            }
        }
        writeln!(out).unwrap();
    }
}
