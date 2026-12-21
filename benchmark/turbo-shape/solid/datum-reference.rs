//! Evaluate each datum directly through the pinned SolidCore operations.

use std::io::{self, BufRead, Write};
use solidcore_ops::{datum as d, measure as m, lines};

pub fn trial() {
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut values = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let id = values.next().unwrap() as usize;
        let [a,b,c,u,v,w,i,j] = std::array::from_fn(|_| {
            std::array::from_fn::<_, 3, _>(|_| values.next().unwrap())
        });
        let angle = values.next().unwrap();
        let l = d::Line { origin: a, direction: i };
        let k = d::Line { origin: b, direction: j };
        let plane = |origin, x: [f64;3], y: [f64;3]| {
            let normal = std::array::from_fn(|n| {
                x[(n+1)%3]*y[(n+2)%3] - x[(n+2)%3]*y[(n+1)%3]
            });
            d::Plane { origin, normal, x }
        };
        let (p,q,r) = (plane(a,u,v), plane(b,v,w), plane(c,w,u));
        let record = solidcore_record::Plane { origin: a.into(), x: u.into(), y: v.into() };
        let samples = [a,b,c];
        let xy = samples.map(|p| [p[0],p[1]]);
        let dirs = [u,v,w];
        let walls = [j];
        let mut emit = |index: usize, row: Option<Vec<f64>>| {
            write!(out, "{id} {index}").unwrap();
            for value in row.unwrap_or_default() {
                write!(out, " {value}").unwrap();
            }
            writeln!(out).unwrap();
        };
        emit(0, m::unit_direction(i).map(|v| v.to_vec()));
        emit(1, m::point_distance(a,b).ok().map(|v| vec![v.value,v.bound]));
        emit(2, m::points_meet(a,b,angle).ok().map(|v| vec![u8::from(v) as f64]));
        emit(3, m::point_bounds_center(samples).map(|v| v.to_vec()));
        emit(4, m::point_displacement(xy[0],xy[1]).ok().map(|v| v.to_vec()));
        emit(5, m::centroid_and_mean_radius(&xy).ok().map(|v| vec![v.centroid[0],v.centroid[1],v.mean_distance]));
        emit(6, m::polyline_2d_closest_point([i[0],i[1]],&xy).ok().flatten().map(|v| vec![v.0,v.1[0],v.1[1]]));
        emit(7, m::line_plane_point(&record,b.into(),j.into()).map(<[f64;3]>::from).map(|v| v.to_vec()));
        emit(8, lines::plane_crossing(b,j,a,p.normal).map(|v| vec![v]));
        emit(9, lines::closest_params(a,i,b,j).map(|v| vec![v.0,v.1]));
        emit(10, d::line_through_points(a,b).ok().map(|v| [v.origin,v.direction].concat()));
        emit(11, d::centroid(&samples).ok().map(|v| v.to_vec()));
        emit(12, d::line_meets_plane(&k,&p).ok().map(|v| v.to_vec()));
        emit(13, d::lines_closest(&l,&k).ok().map(|v| vec![v.0[0],v.0[1],v.0[2],v.1]));
        emit(14, d::planes_meet(&p,&q).ok().map(|v| [v.origin,v.direction].concat()));
        emit(15, d::three_planes(&p,&q,&r).ok().map(|v| v.to_vec()));
        emit(16, d::plane_through_line_and_point(&l,b).ok().map(|v| [v.origin,v.normal,v.x].concat()));
        emit(17, d::plane_through_points(a,b,c).ok().map(|v| [v.origin,v.normal,v.x].concat()));
        emit(18, d::plane_through_lines(&l,&k).ok().map(|v| [v.origin,v.normal,v.x].concat()));
        emit(19, d::midplane(&p,&q).ok().map(|v| [v.origin,v.normal,v.x].concat()));
        emit(20, d::plane_perpendicular_through_line(&p,&l).ok().map(|v| [v.origin,v.normal,v.x].concat()));
        emit(21, d::plane_through_point(&p,b).ok().map(|v| [v.origin,v.normal,v.x].concat()));
        emit(22, d::plane_at_angle(&p,&l,angle).ok().map(|v| [v.origin,v.normal,v.x].concat()));
        let axis = p.normal;
        let carrier = match (id+id/24)%5 {
            0 => d::Analytic::Plane { point: a, normal: axis },
            1 => d::Analytic::Cylinder { origin: a, axis, radius: 2. },
            2 => d::Analytic::Cone {
                apex: std::array::from_fn(|k| a[k]-4.*axis[k]),
                axis, half_angle: 0.5_f64.atan()
            },
            3 => d::Analytic::Sphere { centre: a, radius: 2. },
            _ => d::Analytic::Torus { centre: a, axis, major: 3., minor: 1. },
        };
        emit(23, d::plane_along_path(a,i,&walls,&dirs).ok().map(|v| [v.origin,v.normal,v.x].concat()));
        emit(24, d::surface_axis(&carrier).ok().map(|v| [v.origin,v.direction].concat()));
        emit(25, d::surface_centre(&carrier).ok().map(|v| v.to_vec()));
        emit(26, d::surface_foot_and_normal(&carrier,b).ok().map(|v| [v.0,v.1].concat()));
        let offset = if id%2 == 0 { 0. } else { angle };
        emit(27, d::facing_point(&carrier,b,j,offset).ok().map(|v| v.to_vec()));
    }
}
