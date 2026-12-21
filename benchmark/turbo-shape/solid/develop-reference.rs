//! Replay SolidCore development and section queries against shared numeric inputs.
use solidcore_ops::{develop as dev, probe, sweep::railed};
use solidcore_record::{brep::{Curve, Curve2, Frame, Surface}, Seg2, Vec2};
use std::io::{self, BufRead, Write};
use std::time::Instant;

fn controls(s: &Seg2) -> [f64; 8] {
    let Seg2::Cubic {p0, p1, p2, p3} = s else { panic!("expected cubic") };
    [p0.x,p0.y,p1.x,p1.y,p2.x,p2.y,p3.x,p3.y]
}

fn timed<T>(measure: bool, mut f: impl FnMut() -> T) -> (T, u128) {
    if !measure {
        return (f(), 0);
    }
    let start = Instant::now();
    for _ in 1..8 {
        std::hint::black_box(f());
    }
    let result = std::hint::black_box(f());
    (result, start.elapsed().as_nanos())
}

pub fn trial(measure: bool) {
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut it = line.split_whitespace();
        let id = it.next().unwrap();
        let kind: usize = it.next().unwrap().parse().unwrap();
        let mut read = || it.next().unwrap().parse::<f64>().unwrap();
        let mut ns = 0;
        let mut fields = Vec::new();
        macro_rules! point { () => { [read(),read(),read()] } }
        macro_rules! uv { () => { [read(),read()] } }
        macro_rules! vec2 { () => { Vec2::new(read(),read()) } }
        macro_rules! array { () => { (0..read() as usize).map(|_|read()).collect::<Vec<_>>() } }
        macro_rules! some { ($value:expr) => {
            if let Some(v)=$value {
                fields.push(1.);
                fields.extend(v);
            } else {
                fields.push(0.);
            }
        } }
        match kind {
            0 | 3 => {
                let (form,radius,half_angle,depth)=(read() as usize,read(),read(),read());
                let frame=Frame{origin:point!(),x_axis:point!(),y_axis:point!()};
                let surface=match form {
                    0=>Surface::Plane{origin:frame.origin,u_axis:frame.x_axis,v_axis:frame.y_axis},
                    1=>Surface::Cylinder{frame,radius},
                    _=>Surface::Cone{frame,radius_at_origin:radius,half_angle},
                };
                if kind==0 {
                    let (uv,p,near)=(uv!(),uv!(),read());
                    some!(dev::chart_point(&surface,depth,uv).ok());
                    some!(dev::chart_param(&surface,depth,p,near).ok());
                    some!(dev::chart_jacobian(&surface,depth,uv).ok().map(|[[a,b],[c,d]]|[a,b,c,d]));
                } else {
                    let target=read();
                    let knots=array!();
                    let poles:Vec<_>=(0..read() as usize).map(|_|point!()).collect();
                    let curve=if poles.iter().all(|v|v[2]==1.) {
                        Curve2::Spline{knots,points:poles.iter().map(|p|[p[0],p[1]]).collect()}
                    } else {
                        Curve2::RationalSpline{knots,homogeneous:poles}
                    };
                    let (edges,time)=timed(measure,||dev::flatten_curves(&surface,depth,std::slice::from_ref(&curve),target));
                    ns=time;
                    if let Err(problem) = &edges {
                        if std::env::var_os("TS_DEVELOP_TRACE").is_some() {
                            eprintln!("{id} {problem:?}");
                        }
                    }
                    match edges.ok().as_deref() {
                        None=>fields.push(0.),
                        Some([dev::FlatEdge::Seg{seg:Seg2::Line{a,b},..}])=>fields.extend([1.,a.x,a.y,b.x,b.y]),
                        Some([dev::FlatEdge::Seg{seg:Seg2::Arc{center,radius,start,sweep},..}])=>{
                            fields.extend([2.,center.x,center.y,*radius,*start,*sweep]);
                        }
                        Some([dev::FlatEdge::Curve{curve,..}])=>{
                            fields.push(3.);
                            match curve {
                                Curve2::Spline{points,..}=>for p in points {fields.extend([p[0],p[1],1.]);},
                                Curve2::RationalSpline{homogeneous,..}=>for p in homogeneous {fields.extend(*p);},
                            }
                        }
                        Some([dev::FlatEdge::Spans{spans,..}])=>{
                            fields.extend([4.,spans.len() as f64]);
                            for piece in spans {
                                fields.extend(piece.t);
                                fields.push(piece.bound);
                                fields.extend(controls(&piece.seg));
                            }
                        }
                        _=>panic!("unexpected edge")
                    }
                }
            }
            1=>{
                let c=std::array::from_fn(|_|read());
                let g=std::array::from_fn(|_|read());
                let (a,b,tol)=(read(),read(),read());
                let fourth=dev::fourth(c,g);
                fields.extend([fourth,dev::remainder(b-a,fourth)]);
                fields.extend(controls(&dev::cubic(vec2!(),vec2!(),vec2!(),vec2!(),b-a)));
                some!(dev::nodes(|x,y|Some(dev::remainder(y-x,fourth)),[a,b],tol));
            }
            2=>{
                let (form,span)=(read() as usize,uv!());
                let curve=match form {
                    0=>Curve::Line{start:point!(),end:point!()},
                    1|2=>{
                        let frame=Frame{origin:point!(),x_axis:point!(),y_axis:point!()};
                        let radii=uv!();
                        if form==1 {Curve::Circle{frame,radius:radii[0]}} else {Curve::Ellipse{frame,radii}}
                    }
                    3=>Curve::Polyline{points:(0..read() as usize).map(|_|point!()).collect()},
                    _=>{
                        let knots=array!();
                        let homogeneous=(0..read() as usize).map(|_|std::array::from_fn(|_|read())).collect();
                        Curve::RationalSpline{knots,homogeneous}
                    }
                };
                let (pieces,time)=timed(measure,||dev::smooth_pieces(&curve,span));
                ns=time;
                if let Some(pieces)=pieces {
                    fields.push(pieces.len() as f64);
                    for piece in pieces {
                        let [a,b]=piece.span();
                        fields.extend([a,b]);
                        fields.extend(piece.rates());
                        fields.push(piece.slack());
                        for t in [a,0.5*(a+b),b] {
                            let (p,d)=piece.at(t).unwrap();
                            fields.extend([p.x,p.y,p.z,d.x,d.y,d.z]);
                        }
                    }
                } else {fields.push(0.);}
            }
            4=>{
                let (size,n,leave)=(read(),read() as usize,point!());
                let points:Vec<_>=(0..read() as usize).map(|_|point!()).collect();
                let ends:Vec<_>=(0..read() as usize).map(|_|[point!(),point!()]).collect();
                fields.push(probe::zone_tolerance_for_size(size));
                if let Ok(frames)=railed::point_frames(&points,leave,n) {
                    fields.push(frames.len() as f64);
                    for f in frames {
                        fields.extend(f.p);
                        fields.extend(f.leave);
                        fields.extend(f.bend);
                        fields.extend(f.bend_change);
                    }
                } else {fields.push(0.);}
                some!(railed::open_section_turns(&ends).ok().map(|v|v.into_iter().map(|b|u8::from(b) as f64)));
            }
            5=>{
                let (form,radius,other,height)=(read() as usize,read(),read(),read());
                let frame=Frame{origin:point!(),x_axis:point!(),y_axis:point!()};
                let surface=match form {
                    0=>Surface::Plane{origin:frame.origin,u_axis:frame.x_axis,v_axis:frame.y_axis},
                    1=>Surface::Cylinder{frame,radius},
                    2=>Surface::Cone{frame,radius_at_origin:radius,half_angle:((other-radius)/height).atan()},
                    3=>Surface::Sphere{frame,radius},
                    4=>Surface::Torus{frame,major_radius:radius,minor_radius:other,tube_start:0.},
                    _=>{
                        let u_knots=array!();
                        let v_knots=array!();
                        let (nu,nv)=(read() as usize,read() as usize);
                        let mut homogeneous=vec![vec![[0.;4];nv];nu];
                        for j in 0..nv {
                            for row in &mut homogeneous {
                                row[j]=std::array::from_fn(|_|read());
                            }
                        }
                        Surface::RationalSpline{u_knots,v_knots,homogeneous}
                    }
                };
                let [u,v]=uv!();
                let p=point!();
                let accept=read();
                let evaluator=probe::SurfaceEvaluator::new(&surface);
                fields.push(u8::from(evaluator.is_some()) as f64);
                if let Some(ev)=evaluator {
                    some!(ev.derivs(u,v).map(|(a,b,c)|a.into_iter().chain(b).chain(c)));
                    some!(ev.project(p,accept));
                    if let Some(net)=ev.net() {
                        fields.push(1.);
                        fields.extend(net.degree.into_iter().chain(net.count).map(|x|x as f64));
                        fields.extend(net.knots.into_iter().flatten());
                        fields.extend(net.ctrl.into_iter().flatten());
                    } else {fields.push(0.);}
                }
            }
            _=>panic!("unknown development case")
        }
        assert!(it.next().is_none());
        write!(out,"{id} {ns}").unwrap();
        for v in fields {write!(out," {v}").unwrap();}
        writeln!(out).unwrap();
    }
}
