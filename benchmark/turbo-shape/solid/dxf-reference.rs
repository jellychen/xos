//! Replay the public SolidCore DXF export and import operations directly.
use solidcore_ops::dxf::{export as e, import as i};
use solidcore_record::{Seg2, Vec2};
use std::io::{self, Read, Write};

fn evaluate([x, y, a, b, r, ratio, scale, start, end, bulge]: [f64; 10]) -> [f64; 58] {
    let p = Vec2 { x, y };
    let axis = Vec2 { x: a, y: b };
    let mut out = [0.; 58];
    let scaled = i::scale_point(p, scale);
    let anchor = e::transform_anchor(p, scale, axis);
    for (idx, flag) in [
        e::arc_fields_finite(start, end),
        e::distinct_degrees(start, end),
        i::finite_degrees(start),
        e::finite_span(start, end),
        e::axis_nonzero(axis),
        i::collapsed_coordinate(p, scaled),
    ]
    .into_iter()
    .enumerate()
    {
        out[idx] = u8::from(flag) as f64;
    }
    out[6] = match i::ellipse_support(p, axis, ratio) {
        i::EllipseSupport::Valid => 0.,
        i::EllipseSupport::InvalidMajor => 1.,
        i::EllipseSupport::CollapsedMinor => 2.,
    };
    out[7..12].copy_from_slice(&[
        i::scale_value(r, scale),
        scaled.x,
        scaled.y,
        anchor.x,
        anchor.y,
    ]);
    if let Ok(d) = e::scaled_positive(r, scale) {
        out[12..14].copy_from_slice(&[1., d]);
    }
    for (idx, result) in [
        (14, e::scaled_axis(axis, scale)),
        (17, e::transformed_point(p, scale, axis)),
    ] {
        if let Ok(q) = result {
            out[idx..idx + 3].copy_from_slice(&[1., q.x, q.y]);
        }
    }
    let fields = |v: e::Bounds| [v.min.x, v.min.y, v.max.x, v.max.y];
    out[20..24].copy_from_slice(&fields(e::union_bounds(p, p, axis, axis)));
    for (idx, result) in [
        (24, e::supporting_circle(p, r)),
        (29, e::ellipse_bounds(p, axis, ratio, start, end)),
        (34, e::point_bounds(&[p, axis, anchor])),
    ] {
        if let Ok(bounds) = result {
            out[idx] = 1.;
            out[idx + 1..idx + 5].copy_from_slice(&fields(bounds));
        }
    }
    let from = e::PathVertex { at: p, bulge };
    if let Some(Seg2::Arc {
        center,
        radius,
        start,
        sweep,
    }) = e::bulge_arc(from, axis)
    {
        out[39..45].copy_from_slice(&[1., center.x, center.y, radius, start, sweep]);
    }
    if let Ok(points) = e::bulged_edge_points(from, axis) {
        out[45] = points.len() as f64;
        for (j, q) in points.into_iter().enumerate() {
            out[46 + j * 2] = q.x;
            out[47 + j * 2] = q.y;
        }
    }
    out
}

fn main() {
    let mut data = Vec::new();
    io::stdin().read_to_end(&mut data).unwrap();
    assert_eq!(data.len() % 80, 0);
    let mut out = io::BufWriter::new(io::stdout().lock());
    for input in data.chunks_exact(80) {
        let row = std::array::from_fn(|j| {
            f64::from_ne_bytes(input[j * 8..j * 8 + 8].try_into().unwrap())
        });
        for x in evaluate(row) {
            out.write_all(&x.to_ne_bytes()).unwrap();
        }
    }
}
