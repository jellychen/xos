"""Build a small reference around pinned SolidCraft source functions, without shipping them."""

from hashlib import sha256
from pathlib import Path
import sys

if len(sys.argv) != 3:
    raise SystemExit("usage: taper-reference.py SOLIDCRAFT CHECKOUT_OUTPUT.rs")
root, out = map(Path, sys.argv[1:])


def pinned(path, digest):
    """Verify the source before selecting functions from the reference."""
    raw = path.read_bytes()
    if sha256(raw).hexdigest() != digest:
        raise ValueError(f"Expected SolidCraft 2e34587 at {path}")
    return raw.decode()



kernel = root / 'crates/kernel-solidcore/src'
faces = pinned(kernel / 'blend.rs', '3a34dbb294ac862a8aec4fb61a576d72a88578a7555c0cecbe7f11392ac39f0b')
blend = pinned(kernel / 'blend_variable.rs', '1b607cce085a1393bd5e3df0cfb1e2c937adfb09f0890a0d40f3ba7616476461')
values = pinned(root / 'crates/kernel-api/src/op_values.rs',
                '4381cee439352fb7b44bc10cb01a0ba6a80ddb52e4ba9d711189c68b9eb2ffdf')


def part(source, first, stop):
    """Select the intact implementation at the verified revision."""
    start = source.index(first)
    return source[start:source.index(stop, start)]


# The adapter supplies the record, fixture pick, and bounding diagonal only.
# Source slicing deliberately fails if the reference layout changes.
code = """
#![allow(dead_code, private_interfaces)]
use cad_geom::det::DetMath;
use cad_geom::vec_geom::Vec3Geom;
use std::collections::BTreeSet;
use solidcore_ops::eval_curve::ExactCurve;
use solidcore_record::{Loop2, Plane, Region2, Vec2, Vec3};
use solidcore_record::brep::{Brep,Curve,Loop,OrientedEdge,Shell,Surface};
use solidcore_ops::{prism::extrude_planar_regions, boolean::boolean, BooleanOp, CheckLevel};

#[derive(Debug)]
enum KernelError { Failed(String), Invalid(String) }
type Result<T> = std::result::Result<T, KernelError>;
mod error { pub type Result<T> = crate::Result<T>; }
fn unsupported(s: &str) -> KernelError {KernelError::Failed(s.into())}
fn too_large(s: &str) -> KernelError {KernelError::Failed(s.into())}
fn guard<T>(_: &str, f: impl FnOnce() -> Result<T>) -> Result<T> { f() }
struct Body { rec: std::sync::Arc<Brep>, edge:usize }
impl Body {
    fn size(&self) -> f64 { (40.0_f64*40.0+30.0*30.0+45.0*45.0).sqrt() }
    fn require_brep(&self,_:&str) -> Result<()> {Ok(())}
}
mod blend_smlib {
    pub fn picked_edges(b:&crate::Body,_:&[crate::Vec3]) -> crate::Result<(Vec<usize>,())>{
        Ok((vec![b.edge],()))
    }
}
fn v3(p:[f64;3])->Vec3 {Vec3::new(p[0],p[1],p[2])}
struct Faces {rec:std::sync::Arc<Brep>, forward:Vec<Option<bool>>}
impl Faces {
    fn of(body:&Body)->Result<Faces>{
        let rec=body.rec.clone();
""" + part(faces, 'let mut forward = vec![None; rec.faces.len()]', 'Ok(Faces { rec, forward') + """
        Ok(Self{rec,forward})
    }
""" + part(faces, 'pub(crate) fn point(&self, v:', '    /// The outward unit normal of face') + part(
    faces, 'pub(crate) fn uses(&self, f:', '\n}\n\n/// The unit direction record') + '\n}\n'
code += part(faces, 'pub(crate) fn curve_tangent(', '\n}\n') + '\n}\n'
code += part(values, 'pub struct RadiusSpline {', 'impl RadiusSpline {') + 'impl RadiusSpline {\n'
code += part(values,'pub fn greville(', '    /// The same radius with its positions')
code += part(values,'pub fn check(&self) -> crate::error::Result<()>', '/// The radius a fillet taper')
code += part(values, 'pub struct Taper {', '/// A section of a surface loft')
code += part(blend,'struct EdgeFrame {', '/// Fillet one straight edge')
code += part(blend,'struct EdgeSetup {', 'pub use solidcraft_kernel_api::op_values::Taper;')
code += part(blend,'pub fn taper(', '/// A constant fillet of')
code += """
fn prism(v:&[(f64, f64)],z:f64,w:f64) -> solidcore_ops::Body {
    let outer=Loop2::polygon(&v.iter().map(|&(x,y)|Vec2::new(x,y)).collect::<Vec<_>>());
    extrude_planar_regions(&Plane::XY,&[Region2{outer,holes:vec![]}],z,w).unwrap()
}
fn main(){
    solidcore_ops::session::set_thread_fixes(solidcore::kernel::UpstreamFixes::NAMES.iter().copied()).unwrap();
    let index=std::env::args().nth(1).map(|x|x.parse::<usize>().unwrap());
    for i in 1..=64 {
        if index.is_some_and(|wanted|wanted!=0 && wanted!=i){continue;}
        let y=1.+(i%8) as f64*0.5;
        let r=if i==2 {3.} else {y+0.25+(i/8) as f64};
        let plate=prism(&[(0.,0.),(40.,0.),(40.,y),(0.,20.)],0.,15.);
        let wall=prism(&[(40.,y),(0.,20.),(0.,30.),(40.,30.)],-15.,30.);
        let native=boolean(plate,wall,BooleanOp::Union).unwrap().unwrap();
        let (rec,order)=native.to_record().unwrap();
        let edge=rec.edges.iter().position(|e|{
            let v=e.vertices.map(|i|rec.vertices[i as usize].point);
            v.into_iter().all(|p|p[1].abs()<1e-8&&(p[2]-15.).abs()<1e-8)
        }).unwrap();
        let body=Body{rec:std::sync::Arc::new(rec),edge};
        let t=taper(&body,Vec3::new(20.,0.,15.),r).unwrap();
        let s=t.start;
        let law=t.spline;
        print!("{y} {r} {}",s.x);
        for a in &law.radii {print!(" {a}");}
        if index.is_none(){println!();continue;}
        let at=native.own_order().edges.iter().position(|&id|id==order.edges[edge]).unwrap();
        let result=solidcore_ops::blend::fillet_variable_from(&native,at,[s.x,s.y,s.z],law.degree,&law.knots,&law.radii);
        if result.is_ok() && native.check(CheckLevel::All).unwrap().is_valid() {
            println!(" {}",native.volume(1e-10).unwrap());
        }else{println!(" 0");}
    }
}
"""
out.write_text(code)
