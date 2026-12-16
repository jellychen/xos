//! Path-based public SDK comparison. All setup and request construction are untimed.
use layerfs_api::{call_json, Client};
use std::path::Path;
use std::time::Instant;

fn main() {
    let path = std::env::args().nth(1).unwrap();
    let base = Path::new(&path);
    let home = base.join("home");
    let source = base.join("data");
    std::fs::create_dir_all(&source).unwrap();
    std::fs::write(source.join("hello"), "hello").unwrap();

    let op = |name: &str, args: &str| {
        let result = call_json(Some(&home), None, name, args, &mut |_| {}, Client::Rust);
        assert!(result.starts_with(r#"{"value""#), "{name} {result}");
        result
    };
    op("store.create", r#"{"name":"shop"}"#);
    op(
        "project.init",
        &format!(r#"{{"project":"shop/app","folder":"{}"}}"#, source.display()),
    );
    op("branch.fork", r#"{"project":"shop/app","name":"work"}"#);
    let target = r#""project":"shop/app","branch":"work","path":"/hello""#;

    for _ in 0..3 {
        for (name, n) in [("file.stat", 1024), ("file.read", 1024), ("file.write", 128)] {
            let args: Vec<_> = (0..n)
                .map(|i| {
                    if name == "file.write" {
                        format!(r#"{{{target},"content":"{:05}"}}"#, i)
                    } else {
                        format!("{{{target}}}")
                    }
                })
                .collect();
            let mut output = Vec::with_capacity(n);
            let start = Instant::now();
            for arg in &args {
                output.push(op(name, arg));
            }
            println!("{name} {:.2}/s", n as f64 / start.elapsed().as_secs_f64());
            if name == "file.write" {
                // Keep the returned commit IDs and prepare all historical requests
                // outside the timing window. Every version must return its own string.
                let requests: Vec<_> = output
                    .iter()
                    .map(|reply| {
                        let doc = layerfs_api::json::parse(reply).unwrap();
                        let id = doc.get("value").unwrap().get_text("commit").unwrap();
                        format!(r#"{{{target},"at":"{id}"}}"#)
                    })
                    .collect();
                let mut reads = Vec::with_capacity(1024);
                let start = Instant::now();
                for i in 0..1024 {
                    reads.push(op("file.read", &requests[i % n]));
                }
                println!("file.read-version {:.2}/s", 1024.0 / start.elapsed().as_secs_f64());
                for (i, reply) in reads.iter().enumerate() {
                    let doc = layerfs_api::json::parse(reply).unwrap();
                    let text = doc.get("value").unwrap().get_text("text").unwrap();
                    assert_eq!(text, format!("{:05}", i % n));
                }
            }
        }
    }
}
