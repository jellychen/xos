//! Test-only adapters. The build script injects the pinned reader bodies into a temporary file.
//! No SolidCraft application code is linked into the kernel or checked in with this harness.
#![allow(dead_code, unused_imports)]

use solidcore_kernel::nurbs::iges::{Entity128, iges_128_surface};
use solidcore_kernel::nurbs::knots::Side;
use solidcore_kernel::Vec3;
use solidcore_step::{p21, read::{Reader, Units}};
use std::env;
use std::path::Path;
use std::str::from_utf8;

#[derive(Debug)]
enum IoError { Invalid(String) }
type Result<T> = std::result::Result<T, IoError>;

// Record adapters for the storage and preferences layers outside the parser.
mod limits {
    pub enum Kind { PointCloud }
    impl Kind {
        pub fn limit(self) -> u64 { 1 << 30 }
    }
    pub fn describe(value: u64) -> String { value.to_string() }
    pub fn how_to_raise() -> &'static str { "fixed test limit" }
}
mod solidcraft_doc {
    pub mod point_cloud {
        pub const MAX_COORD: f64 = 1e9;
        pub const MAX_COLUMNS: usize = 64;
        #[derive(Debug, Default)]
        pub struct Complex { pub columns: Vec<Column> }
        #[derive(Debug)]
        pub struct Column {
            pub name: String,
            pub on: On,
            pub integer: bool,
            pub values: Floats,
        }
        #[derive(Debug)]
        pub struct Floats(pub std::sync::Arc<[f32]>);
        #[derive(Debug)]
        pub enum On { Point }
    }
}
mod ply_complex {
    pub struct PlyCloud {
        pub positions: Vec<[f64;3]>,
        pub colors: Option<Vec<[u8;3]>>,
        pub complex: super::solidcraft_doc::point_cloud::Complex,
        pub vertices: u64,
        pub bad_faces: u64,
        pub cells_left_out: u64,
        pub skipped: u64,
    }
}
mod solidcraft_geom {
    pub use cad_mesh::Mesh;
    use cad_values::Vec3;
    use cad_geom::det::DetMath;
    use cad_geom::prelude::*;
    pub mod prelude {
        pub use super::MeshGeom as _;
        pub use cad_geom::prelude::*;
    }
    pub trait MeshGeom {
        fn crease_corner_normals(&self, angle: f64, groups: Option<&[u32]>) -> Result<Vec<[Vec3;3]>,String>;
    }
    impl MeshGeom for Mesh {
        // @upstream-crease
    }
}
mod threemf {
    use cad_values::Vec3;
    // @upstream-object
}
mod stl {
    use crate::{IoError, Result};
    // @upstream-stl
}
mod obj {
    use crate::solidcraft_geom;
    // @upstream-obj
}
mod pcd {
    use crate::solidcraft_doc;
    // @upstream-pcd
}
mod ply {
    // @upstream-ply
    pub fn points(bytes: &[u8]) -> Vec<Vertex> {
        let mut data = vec![];
        walk(bytes, &mut |_| true, &mut |p| data.push(p), None).unwrap();
        data
    }
}
mod xyz {
    use crate::{solidcraft_doc, IoError, Result};
    use cad_values::Vec3;
    use solidcraft_doc::point_cloud::MAX_COORD;
    // @upstream-xyz
    pub fn points(bytes: &[u8]) -> CloudFile {
        let mut sink = Keep {
            origin: None, out: CloudFile::default(), scale: 1.0, colored:false, bad:0, max:5_000_000,
        };
        assert_eq!(read_xyz(bytes, &mut sink).unwrap(),1);
        assert_eq!(sink.bad,0);
        sink.out.origin=sink.origin.unwrap();
        sink.out
    }
}

// This independent analytic evaluation never calls a spline evaluation routine.
fn bernstein(n: usize, i: usize, t: f64) -> f64 {
    let choose = (0..i).fold(1, |a,k| a*(n-k)/(k+1));
    (choose as f64)*t.powi(i as i32)*(1.0-t).powi((n-i) as i32)
}

fn measure(samples:&mut Vec<u8>, id: usize, kind: usize, point: impl Fn(f64,f64)->[f64;3]) -> f64 {
    let p=1+(id+kind*2)%5;
    let q=1+(id/5+kind)%4;
    let mut worst=0.0_f64;
    for u in [0.,0.25,0.5,0.75,1.] {
        for v in [0.,0.375,1.] {
            let mut sum=[0.0;4];
            for j in 0..=q {
                for i in 0..=p {
                    let w=if kind==0 {1.} else {1.+((id+i+5*j)%7) as f64/8.};
                    let coefficient=w*bernstein(p,i,u)*bernstein(q,j,v);
                    let control=[id as f64-2500.+i as f64/8.,j as f64/2.,
                                 (((id+11*i+17*j)%31) as f64-15.)/8.,1.];
                    for k in 0..4 { sum[k]+=control[k]*coefficient; }
                }
            }
            for (k,x) in point(u,v).into_iter().enumerate() {
                samples.extend_from_slice(&x.to_le_bytes());
                let err=(x-sum[k]/sum[3]).abs();
                assert!(err<1e-10,"surface {id}, variant {kind}, uv={u} {v}, error {err}");
                worst=worst.max(err);
            }
        }
    }
    worst
}

fn step(samples:&mut Vec<u8>,bytes: &[u8],id:usize,kind:usize) -> f64 {
    let data=p21::parse(from_utf8(bytes).unwrap()).unwrap();
    assert!(data.duplicates.is_empty());
    let mut reader=Reader::new(&data,Units{len:1.,ang:1.});
    let mut keys=data.entities.iter().filter(|(_,e)|e.has("B_SPLINE_SURFACE_WITH_KNOTS"));
    let entity=*keys.next().unwrap().0;
    assert!(keys.next().is_none());
    let patch=reader.surface(entity).unwrap();
    measure(samples,id,kind,|u,v| patch.point(u,v).unwrap())
}

fn iges(samples:&mut Vec<u8>,bytes: &[u8],id:usize,kind:usize) -> f64 {
    // Independent transport adapter for the native NLib entity constructor.
    let mut text=String::new();
    for line in from_utf8(bytes).unwrap().lines() {
        assert_eq!(line.len(),80);
        if &line[72..73]=="P" {text.push_str(line[..64].trim());}
    }
    let fields:Vec<f64>=text.strip_suffix(';').unwrap().split(',').map(|s|s.parse().unwrap()).collect();
    assert_eq!(fields[0],128.);
    let (m,n,p,q)=(fields[1] as usize,fields[2] as usize,fields[3] as usize,fields[4] as usize);
    assert_eq!((m,n),(p,q));
    let a=10+m+p+2;
    let b=a+n+q+2;
    let c=b+(m+1)*(n+1);
    let end=c+3*(m+1)*(n+1);
    assert_eq!(fields.len(),end+4);
    let mut weights=vec![vec![0.;n+1];m+1];
    let mut positions=vec![vec![Vec3::new(0.,0.,0.);n+1];m+1];
    for i in 0..=m {
        for j in 0..=n {
            let k=i+(m+1)*j;
            weights[i][j]=fields[b+k];
            let xyz=&fields[c+3*k..];
            positions[i][j]=Vec3::new(xyz[0],xyz[1],xyz[2]);
        }
    }
    let entity=Entity128{k1:m,k2:n,m1:p,m2:q,s:&fields[10..a],t:&fields[a..b],
        w:&weights,pts:&positions,u:[fields[end],fields[end+1]],v:[fields[end+2],fields[end+3]]};
    let surface=iges_128_surface(&entity).unwrap();
    let side=|v| if v==1. {Side::Right} else {Side::Left};
    measure(samples,id,kind,|u,v|{
        let x=surface.eval(u,v,side(u),side(v)).unwrap();
        [x.x,x.y,x.z]
    })
}

fn check_scan(bytes:&[u8],id:usize,name:&str) {
    let count=2+id%19;
    let expected=|j:usize| ([id as f64-2500.+j as f64/8.,(id%41) as f64-(j%7) as f64,
                            (j*j) as f64/8.],[id as u8,(j*19) as u8,(id+17*j) as u8]);
    match name {
        "ply" => {
            let rows=ply::points(bytes);
            assert_eq!(rows.len(),count);
            for (j,(p,color)) in rows.into_iter().enumerate() {assert_eq!((p,color.unwrap()),expected(j));}
        }
        "pcd" => {
            let data=pcd::read_pcd_cloud(bytes,5_000_000).unwrap();
            let colors=data.colors.unwrap();
            assert_eq!(data.positions.len(),count);
            let column=&data.complex.columns[0];
            assert_eq!(column.name,"intensity");
            for j in 0..count {
                assert_eq!((data.positions[j],colors[j]),expected(j));
                assert_eq!(column.values.0[j],(id%512) as f32-256.+j as f32/4.);
            }
        }
        _ => {
            let data=xyz::points(bytes);
            assert_eq!(data.source_points,count as u64);
            assert_eq!(data.points.len(),3*count);
            for j in 0..count {
                let (mut point,color)=expected(j);
                for k in 0..3 {
                    point[k]-=expected(0).0[k];
                    assert_eq!(data.points[3*j+k] as f64,point[k]);
                }
                assert_eq!(data.colors[j*3..j*3+3],color);
            }
            assert_eq!([data.origin.x,data.origin.y,data.origin.z],expected(0).0);
        }
    }
}

fn check_mesh(bytes:&[u8],id:usize,name:&str) {
    let x=id as f64-2500.;
    let p=[[x,0.,0.],[x+1.+(id%7) as f64/8.,0.,0.],[x,2.+(id%13) as f64/4.,0.],
           [x,0.,1.+(id%17) as f64/2.]];
    let expected=[[0usize,2,1],[0,1,3],[0,3,2],[1,2,3]].map(|t|t.map(|v|p[v]));
    if name=="obj" {
        let (objects,warnings)=obj::read_obj(bytes,"test").unwrap();
        assert!(warnings.is_empty());
        assert_eq!(objects.len(),1);
        let object=&objects[0];
        assert_eq!(object.triangles.len(),4);
        for (i,t) in object.triangles.iter().enumerate() {
            let points=t.map(|k|{let v=object.positions[k as usize];[v.x,v.y,v.z]});
            assert_eq!(points,expected[i]);
        }
    } else {
        let triangles=stl::read_stl(bytes).unwrap();
        assert_eq!(triangles.len(),4);
        for (i,t) in triangles.iter().enumerate(){
            assert_eq!(t.map(|p|p.map(f64::from)),expected[i]);
        }
    }
}

fn main(){
    let args:Vec<_>=env::args().collect();
    let rounds:usize=args[2].parse().unwrap();
    println!("lane,cases,max_position_error");
    for name in ["step-a","step-b","step-c","iges-a","iges-b","iges-c",
                 "xyz","pts","asc","ply","pcd","stl","stla","obj"] {
        let data=std::fs::read(Path::new(&args[1]).join(format!("{name}.bin"))).unwrap();
        let mut input=data.as_slice();
        let mut samples=Vec::new();
        let mut worst=0.0_f64;
        for id in 0..rounds {
            let size=u32::from_le_bytes(input[..4].try_into().unwrap()) as usize;
            let bytes=&input[4..4+size];
            input=&input[4+size..];
            let kind=(name.as_bytes().last().unwrap()-b'a') as usize;
            match name {
                n if n.starts_with("step") => worst=worst.max(step(&mut samples,bytes,id,kind)),
                n if n.starts_with("iges") => worst=worst.max(iges(&mut samples,bytes,id,kind)),
                "stl"|"stla"|"obj"=>check_mesh(bytes,id,name),
                _=>check_scan(bytes,id,name)
            }
        }
        assert!(input.is_empty());
        if !samples.is_empty() {
            std::fs::write(Path::new(&args[3]).join(format!("{name}.points")),samples).unwrap();
        }
        println!("{name},{rounds},{worst:e}");
    }
}
