//! Time the six public branch operations through the upstream in-process Rust API.
use layerfs_api::{call_json, Client};
use std::{path::Path, time::{Duration, Instant}};

fn main() {
    let dir = std::env::args().nth(1).unwrap();
    let home = Path::new(&dir).join("home");
    if std::env::args().nth(2).as_deref() == Some("tree") {
        // Measure the same public API as the six-call probe. The driver creates
        // the input histories and exports every resulting tree outside the timer.
        let query = r#"{"project":"shop/app","branch":"left"}"#;
        let ready = call_json(Some(&home), None, "branch.get", query, &mut |_| {}, Client::Rust);
        assert!(ready.starts_with(r#"{"value""#), "{ready}");
        let input = r#"{"project":"shop/app","branch":"left","from":"right"}"#;
        let start = Instant::now();
        let response = call_json(Some(&home), None, "branch.merge", input, &mut |_| {}, Client::Rust);
        let elapsed = start.elapsed();
        println!("{}\n{response}", elapsed.as_nanos());
        return;
    }
    let folder = Path::new(&dir).join("source");
    std::fs::create_dir_all(&folder).unwrap();
    std::fs::write(folder.join("initial"), "root").unwrap();
    let call = |name: &str, fields: &str| {
        let input = format!(r#"{{"project":"shop/app"{fields}}}"#);
        let start = Instant::now();
        let response = call_json(Some(&home), None, name, &input, &mut |_| {}, Client::Rust);
        let duration = start.elapsed();
        assert!(response.starts_with(r#"{"value""#), "{name} {response}");
        duration
    };
    let setup = call_json(Some(&home), None, "store.create", r#"{"name":"shop"}"#,
        &mut |_| {}, Client::Rust);
    assert!(setup.starts_with(r#"{"value""#), "{setup}");
    call("project.init", &format!(r#","folder":"{}""#, folder.display()));
    const N: usize = 16;
    for run in 0..3 {
        let mut elapsed = [Duration::ZERO; 6];
        for i in 0..N {
            let index = run*N+i;
            let a = format!("a{index}");
            let b = format!("b{index}");
            for branch in [&a, &b] {
                elapsed[0] += call("branch.fork", &format!(r#","name":"{branch}""#));
            }
            for branch in [&a, &b] {
                elapsed[1] += call("branch.get", &format!(r#","branch":"{branch}""#));
            }
            elapsed[2] += call("branch.list", "");
            for branch in [&a, &b] {
                call("file.write", &format!(r#","branch":"{branch}","path":"/{branch}","content":"{branch}""#));
            }
            elapsed[3] += call("branch.merge", &format!(r#","branch":"{a}","from":"{b}""#));
            elapsed[4] += call("branch.publish", &format!(r#","branch":"{a}""#));
            for branch in [&a, &b] {
                elapsed[5] += call("branch.remove", &format!(r#","branch":"{branch}""#));
            }
        }
        for (index, name) in ["fork","get","list","merge","publish","remove"].iter().enumerate() {
            let count = if matches!(index,0|1|5) {2*N} else {N};
            println!("{name} {:.3}", count as f64 / elapsed[index].as_secs_f64());
        }
    }
}
