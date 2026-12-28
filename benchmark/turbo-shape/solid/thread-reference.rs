//! Export nominal tables and replay upstream queries in a separate Rust process.
use solidcore_ops::threads as api;
use solidcore_threads::threads::{
    catalogue::{FamilyThread, Item},
    pipe,
    types::Side,
};

fn catalogue() {
    for (series, card) in Item::ALL.into_iter().zip(api::items()) {
        let values = series.threads();
        let (lo, hi) = series.form().flanks.unwrap_or((0., 0.));
        println!(
            "item|{:?}|{}|{:?}|{}|{:?}|{}|{}|{:?}|{:?}|{}|{:?}|{lo}|{hi}",
            card.item,
            card.name,
            card.group,
            card.group_name,
            card.family,
            card.sides.external,
            card.sides.internal,
            card.unit,
            card.profile,
            card.off_list_sizes,
            card.tip
        );
        for t in values {
            let d = t.dimensions().unwrap();
            let mask =
                u8::from(t.takes_side(Side::External)) + 2 * u8::from(t.takes_side(Side::Internal));
            let mut extra = vec![];
            match t.family_thread() {
                FamilyThread::Pipe(p) => match p.basic() {
                    Ok(pipe::Basic::American(b)) => {
                        extra = vec![b.e1, b.height, b.l1, b.l2];
                        if matches!(p.series(), pipe::Series::Npsm | pipe::Series::Npsl) {
                            extra[3] = b.outside_diameter;
                            extra.push(p.size().in_sixteenths() as f64);
                        }
                    }
                    Ok(pipe::Basic::Iso(b)) => {
                        extra = vec![b.pitch_diameter, b.minor];
                        if p.series().is_taper() {
                            let data = pipe::iso::taper(pipe::Series::R, p.size()).unwrap();
                            extra.extend([
                                data.gauge_length.unwrap().nominal,
                                data.useful_thread_min.unwrap().at_nominal,
                            ]);
                        }
                        extra.resize(4, 0.);
                        extra.push(p.size().in_sixteenths() as f64);
                    }
                    Err(_) => panic!("{p:?}"),
                },
                FamilyThread::Hose(h) => {
                    let b = h.basic().unwrap();
                    extra = vec![b.pitch_diameter, b.minor];
                    if let Some((minor, pitch, major)) = b.coupling_basic {
                        extra.extend([minor, pitch, major]);
                    }
                }
                FamilyThread::Knuckle(_)
                | FamilyThread::Pg(_)
                | FamilyThread::Sti(_)
                | FamilyThread::Whitworth(_) => {
                    extra = vec![
                        d.pitch_diameter.unwrap(),
                        d.minor_internal.unwrap(),
                        d.root_external.unwrap_or(0.),
                        d.major_internal.unwrap_or(0.),
                    ];
                    if let FamilyThread::Sti(sti) = t.family_thread() {
                        extra.push(sti.nominal_diameter());
                    }
                }
                _ => {}
            }
            println!(
                "size|{}|{}|{}|{}|{}",
                t.designation(),
                d.major,
                d.pitch,
                mask,
                extra
                    .iter()
                    .map(|x| x.to_string())
                    .collect::<Vec<_>>()
                    .join(", ")
            );
        }
    }
}

use solidcore_record::threads::{CustomProfile, ThreadClass, ThreadSide};
use std::io::{self, BufRead};

fn trial(name: &str, side: ThreadSide, class: Option<&ThreadClass>, level: f64) {
    let inside = side == ThreadSide::Internal;
    let mut query = format!("{name}\t{} {level}", inside as u8);
    if let Some(c) = class {
        let Ok(made) = api::limits(name, c) else {
            return;
        };
        // modelled_groove uses native limits, before display rounding in limits_mm.
        let scale = if made.unit == solidcore_record::threads::ThreadUnit::Inch {
            25.4
        } else {
            1.
        };
        let l = made.limits;
        for v in [
            l.major_min,
            l.major_max,
            l.pitch_min,
            l.pitch_max,
            l.minor_min,
            l.minor_max,
        ] {
            query.push_str(&format!(" {}", v.map(|x| x * scale).unwrap_or(-1.)));
        }
    }
    let (lo, hi) = api::span(name, side).unwrap();
    let mut row = vec![lo, hi];
    let groove = api::modelled_groove(name, side, class);
    if class.is_none() {
        assert_eq!(groove, api::groove(name, side));
    }
    if let Ok(g) = groove {
        let r = g.crest_r + (g.root_r - g.crest_r) * level;
        let (a, b) = api::groove_extents(&g, r);
        let shifted = api::groove_at_major(&g, 2. * g.crest_r + g.pitch);
        let (points, wide) = api::groove_section(&g, g.crest_r);
        row.extend([
            g.flank_lo,
            g.flank_hi,
            g.crest_r,
            g.crest_flat,
            g.root_r,
            g.basic_depth,
            g.pitch,
            g.taper.unwrap_or(-1.),
            g.gauge_length.unwrap_or(-1.),
            g.thread_length.unwrap_or(-1.),
            api::groove_width(&g, r),
            a,
            b,
            api::groove_major_r(&g),
            shifted.crest_r,
            shifted.root_r,
            api::groove_start_major(&g),
            api::groove_reach(&g),
            api::modelled_crest_diameter(name, side, class).unwrap(),
            wide,
        ]);
        for point in points {
            row.extend(point);
        }
    }
    println!(
        "{query}\t{}",
        row.iter()
            .map(|x| x.to_string())
            .collect::<Vec<_>>()
            .join(" ")
    );
}

fn series() {
    for (i, info) in api::items().into_iter().enumerate() {
        let item = info.item;
        assert_eq!(info, api::item(item));
        let names = api::designations(item);
        println!(
            "{i}\t{}\t{}\t{}\t{}",
            info.name,
            api::largest_major(item).unwrap_or(-1.),
            names.len(),
            info.group_name
        );
        for name in names {
            let t = api::find(&name).unwrap();
            let d = t.dimensions_mm;
            let size = api::size_of(item, d.major, d.pitch).unwrap();
            let write = api::write_size(item, d.major, d.pitch).unwrap();
            let spell = api::spell(&name, Some("demo"), true).unwrap();
            let sizes = api::sizes_at(item, d.major);
            println!("{}\t{size}\t{write}\t{spell}\t{}", name, sizes.join("|"));
        }
        for side in [ThreadSide::External, ThreadSide::Internal] {
            println!("on\t{}", api::designations_on(item, side).join("|"));
        }
    }
}

fn cases() {
    for info in api::items() {
        let mut names = api::designations(info.item);
        if matches!(info.item, solidcore_record::threads::ThreadItem::BsptR) {
            names.extend(api::designations_on(info.item, ThreadSide::Internal));
        }
        for name in names {
            let t = api::find(&name).unwrap();
            for side in [ThreadSide::External, ThreadSide::Internal] {
                trial(&name, side, None, 0.375);
            }
            for c in &t.classes {
                trial(&name, c.side, Some(c), 0.625);
            }
        }
    }
}

fn custom() {
    for (i, line) in io::stdin().lock().lines().enumerate() {
        let line = line.unwrap();
        let args: Vec<f64> = line
            .split_whitespace()
            .map(|s| s.parse().unwrap())
            .collect();
        let profile = [
            CustomProfile::V(args[3]),
            CustomProfile::Trapezoidal,
            CustomProfile::Acme,
            CustomProfile::MetricButtress,
            CustomProfile::InchButtress,
            CustomProfile::Square,
        ][args[0] as usize];
        match api::custom_designation(profile, args[1], args[2]) {
            Ok(name) => {
                println!("name\t{name}");
                trial(
                    &name,
                    if i % 5 < 2 {
                        ThreadSide::External
                    } else {
                        ThreadSide::Internal
                    },
                    None,
                    args[4],
                );
            }
            Err(_) => println!("name\t-"),
        }
    }
}
fn stock() {
    use solidcore_threads::threads::tap_drills as tap;
    for (key, data) in [
        ("Unc", tap::ISO_UNC_DRILLS.as_slice()),
        ("Unf", &tap::ISO_UNF_DRILLS),
        ("G", &tap::ISO_G_DRILLS),
        ("Rp", &tap::ISO_RP_DRILLS),
        ("Oversize", &tap::OVERSIZE_STEPS),
    ] {
        for &(size, value) in data {
            println!("{key} {size} {value}");
        }
    }
    for entry in tap::HANDBOOK {
        for (class, table) in [(1, entry.table_a3_1), (2, entry.table_a3_2)] {
            for &(drill, _) in table {
                println!(
                    "Handbook {} {} {drill} {class}",
                    entry.size, entry.tpi_halves
                );
            }
        }
    }
}
fn drill(name: &str) {
    use solidcore_record::threads::TapDrillFrom;
    let Ok(default) = api::default_drill(name) else {
        println!("{name}\t-");
        return;
    };
    let diameter = api::default_tap_drill(name).unwrap();
    assert_eq!(diameter, default.diameter_mm);
    let (lo, hi) = api::tap_drill_range(name, None).unwrap();
    let mut data = vec![
        diameter,
        default.from_table.map_or(-1., |table| table as u8 as f64),
        lo,
        hi,
    ];
    for row in api::tap_drills(name).unwrap() {
        let source = match row.from {
            TapDrillFrom::Table { table } => table as u8,
            TapDrillFrom::PgRule => 7,
            TapDrillFrom::BasicMinor => 8,
        };
        data.extend([row.diameter_mm, source as f64]);
        if let Some(v) = row.drill {
            data.extend([
                v.class as u8 as f64,
                v.percent_of_thread.unwrap_or(-1) as f64,
                v.probable_oversize.unwrap_or(-1.),
                v.probable_hole.unwrap_or(-1.),
                v.probable_hole_mm.unwrap_or(-1.),
                v.percent_at_probable_hole.unwrap_or(-1) as f64,
                v.not_in_iso_r_235 as u8 as f64,
            ]);
        }
    }
    println!(
        "{name}\t{}",
        data.iter()
            .map(|v| v.to_string())
            .collect::<Vec<_>>()
            .join(" ")
    );
}
fn drills() {
    for info in api::items() {
        for name in api::designations(info.item) {
            drill(&name);
        }
        if matches!(info.item, solidcore_record::threads::ThreadItem::BsptR) {
            for name in api::designations_on(info.item, ThreadSide::Internal) {
                drill(&name);
            }
        }
    }
    for name in io::stdin().lock().lines() {
        drill(&name.unwrap());
    }
}
fn fits() {
    use solidcore_record::threads::FitRule;
    for (i, info) in api::items().into_iter().enumerate() {
        let item = info.item;
        let names = api::designations(item);
        let max = api::largest_major(item).unwrap_or(32.);
        for (j, name) in names.iter().enumerate() {
            let dims = api::find(name).unwrap().dimensions_mm;
            let side = if j % 3 == 0 {
                ThreadSide::External
            } else {
                ThreadSide::Internal
            };
            let rule = if j % 4 == 1 {
                FitRule::DrillOnly
            } else {
                FitRule::Nominal
            };
            for d in [
                dims.major,
                dims.major + dims.pitch * if j % 2 == 0 { 1.35 } else { -1.42 },
            ] {
                let label = api::fit(item, d, side, rule).unwrap_or_else(|| "-".to_string());
                let ok = api::fits(name, side, d).unwrap();
                println!(
                    "{i} {} {} {d}\t{name}\t{label}\t{}",
                    side as u8, rule as u8, ok as u8
                );
            }
        }
        for side in [ThreadSide::External, ThreadSide::Internal] {
            for rule in [FitRule::Nominal, FitRule::DrillOnly] {
                for d in [0., 0.00001, max * 1.05, max * 1.4, 2.5 * max, 15000.] {
                    let label = api::fit(item, d, side, rule).unwrap_or_else(|| "-".to_string());
                    println!("{i} {} {} {d}\t-\t{label}\t-", side as u8, rule as u8);
                }
            }
        }
    }
}
fn replay_fit() {
    use solidcore_record::threads::FitRule;
    let items = api::items();
    for line in io::stdin().lock().lines() {
        let row = line.unwrap();
        let (args, name) = row.split_once('\t').unwrap();
        let mut it = args.split_whitespace();
        let item = items[it.next().unwrap().parse::<usize>().unwrap()].item;
        let side = if it.next() == Some("0") {
            ThreadSide::External
        } else {
            ThreadSide::Internal
        };
        let rule = if it.next() == Some("0") {
            FitRule::Nominal
        } else {
            FitRule::DrillOnly
        };
        let d = it.next().unwrap().parse::<f64>().unwrap();
        let label = api::fit(item, d, side, rule).unwrap_or_else(|| "-".to_string());
        let ok = if name == "-" {
            "-".to_string()
        } else {
            (api::fits(name, side, d).unwrap() as u8).to_string()
        };
        println!("{label}\t{ok}");
    }
}
fn grade(name: &str, c: &ThreadClass) {
    let side = c.side;
    let mut values = Vec::new();
    if let Ok(result) = api::limits(name, c) {
        for l in [result.limits, result.limits_mm] {
            for x in [
                l.major_min,
                l.major_max,
                l.pitch_min,
                l.pitch_max,
                l.minor_min,
                l.minor_max,
            ] {
                values.push(x.unwrap_or(-1.));
            }
        }
    }
    let (lo, hi) = api::tap_drill_range(name, Some(c)).unwrap_or((-1., -1.));
    values.extend([
        lo,
        hi,
        api::modelled_crest_diameter(name, side, Some(c)).unwrap_or(-1.),
    ]);
    if let Ok(g) = api::modelled_groove(name, side, Some(c)) {
        values.extend([g.crest_r, g.crest_flat, g.root_r, g.basic_depth]);
    }
    println!(
        "{}\t{}\t{}\t{}",
        name,
        side as u8,
        c.name,
        values
            .iter()
            .map(|x| x.to_string())
            .collect::<Vec<_>>()
            .join(" ")
    );
}
fn grades() {
    for (i, info) in api::items().into_iter().enumerate() {
        let mut names = api::designations(info.item);
        if i == 15 {
            names.extend(api::designations_on(info.item, ThreadSide::Internal));
        }
        for name in names {
            let t = api::find(&name).unwrap();
            println!(
                "series\t{i}\t{name}\t{}",
                t.classes
                    .iter()
                    .map(|c| format!("{}:{}", c.side as u8, c.name))
                    .collect::<Vec<_>>()
                    .join("|")
            );
            for c in &t.classes {
                grade(&name, c);
            }
        }
    }
}
fn grade_queries() {
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut args = line.split('\t');
        let name = args.next().unwrap();
        let side = if args.next() == Some("1") {
            ThreadSide::Internal
        } else {
            ThreadSide::External
        };
        let c = ThreadClass {
            side,
            name: args.next().unwrap().to_owned(),
        };
        grade(name, &c);
    }
}
fn read_sizes() {
    let items = api::items();
    for row in io::stdin().lock().lines() {
        let line = row.unwrap();
        let fields: Vec<_> = line.split('\t').collect();
        let name = if fields.len() == 1 {
            line.clone()
        } else {
            let item = items[fields[0].parse::<usize>().unwrap()].item;
            match api::write_size(item, fields[1].parse().unwrap(), fields[2].parse().unwrap()) {
                Ok(label) => label,
                Err(_) => {
                    println!("-");
                    continue;
                }
            }
        };
        let Ok(s) = api::find(&name) else {
            println!("{name}\t-");
            continue;
        };
        let grades = s
            .classes
            .iter()
            .map(|c| format!("{}:{}", c.side as u8, c.name))
            .collect::<Vec<_>>()
            .join("|");
        println!(
            "{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}",
            name,
            s.designation,
            s.item as u8,
            s.listed as u8,
            s.left_hand as u8,
            s.starts,
            s.class.as_deref().unwrap_or("-"),
            s.dimensions_mm.major,
            s.dimensions_mm.pitch,
            grades
        );
    }
}
fn main() {
    match std::env::args().nth(1).as_deref() {
        Some("--catalogue") => catalogue(),
        Some("--series") => series(),
        Some("--custom") => custom(),
        Some("--fits") => fits(),
        Some("--replay-fit") => replay_fit(),
        Some("--read") => read_sizes(),
        Some("--grades") => grades(),
        Some("--grade-queries") => grade_queries(),
        Some("--stock") => stock(),
        Some("--drills") => drills(),
        Some("--cases") => cases(),
        _ => panic!("expected a reference mode"),
    }
}
