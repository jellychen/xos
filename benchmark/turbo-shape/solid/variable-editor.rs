//! Compare pinned RadiusSpline operations without linking the SolidCraft application.
//! SMLib remains the primary reference for mapped radius jets and geometry.

pub enum KernelError {
    Invalid(String),
}

mod error {
    pub type Result<T> = std::result::Result<T, crate::KernelError>;
}

include!(env!("VARIABLE_SOURCE"));

use std::io::{self, BufRead};

fn emit(law: Option<RadiusSpline>) {
    if let Some(law) = law {
        print!(" {} {}", law.degree, law.radii.len());
        for value in law.knots.iter().chain(&law.radii).chain(&law.greville()) {
            print!(" {}", value.to_bits());
        }
    } else {
        print!(" 0");
    }
}

fn main() {
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut fields = line.split_whitespace();
        let smooth = fields.next().unwrap() == "1";
        let numbers = fields
            .map(|t| t.parse::<f64>().unwrap())
            .collect::<Vec<_>>();
        let stations = numbers
            .chunks_exact(2)
            .map(|p| (p[0], p[1]))
            .collect::<Vec<_>>();
        let Ok(law) = RadiusSpline::of_points(&stations, smooth) else {
            println!("0");
            continue;
        };
        if law.check().is_err() {
            println!("0");
            continue;
        }
        emit(Some(law.reversed()));
        emit(law.insert(0.359417));
        emit(law.remove(law.radii.len() / 2));
        let samples = (0..=20)
            .map(|i| law.eval(i as f64 / 20.))
            .collect::<Vec<_>>();
        emit(Some(law));
        for value in samples {
            print!(" {}", value.to_bits());
        }
        println!();
    }
}
