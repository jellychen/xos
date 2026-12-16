//! Persist two confirmed file revisions and check their IDs after process death.
use layerfs_api::{call_json, Client};
use layerfs_protocol::sdk::SdkValue;
use std::io::{Read, Write};

extern "C" {
    fn sqlite3_vfs_find(name: *const std::ffi::c_char) -> *mut std::ffi::c_void;
    fn ReceiptInstall(vfs: *mut std::ffi::c_void);
    fn ReceiptArm();
    fn ReceiptReport();
}
use std::path::Path;

fn main() {
    let args: Vec<_> = std::env::args().collect();
    let base = Path::new(&args[2]);
    let job = std::env::var("STRATA_RECEIPT_JOB");
    if job.is_ok() && args[1] == "write" {
        // The test VFS forwards to the SQLite library linked into this SDK executable.
        unsafe { ReceiptInstall(sqlite3_vfs_find(std::ptr::null())) };
    }
    let home = base.join("home");
    let op = |name: &str, data: &str| {
        let reply = call_json(Some(&home), None, name, data, &mut |_| {}, Client::Rust);
        assert!(reply.starts_with(r#"{"value""#), "{name} {reply}");
        layerfs_api::json::parse(&reply).unwrap()
    };
    let target = r#""project":"shop/app","branch":"work","path":"/hello""#;
    if args[1] == "write" {
        let source = base.join("data");
        std::fs::create_dir(&source).unwrap();
        std::fs::write(source.join("hello"), "hello").unwrap();
        op("store.create", r#"{"name":"shop"}"#);
        op(
            "project.init",
            &format!(r#"{{"project":"shop/app","folder":"{}"}}"#, source.display()),
        );
        op("branch.fork", r#"{"project":"shop/app","name":"work"}"#);
        let publish = |value: &str| {
            let bytes = value.repeat(4096);
            let reply = op("file.write", &format!(r#"{{{target},"content":"{bytes}"}}"#));
            reply.get("value").unwrap().get_text("commit").unwrap().to_owned()
        };
        let first = publish("a");
        let second = publish("b");
        println!("ready {first} {second}");
        std::io::stdout().flush().unwrap();
        let mut signal = [0u8; 1];
        std::io::stdin().read_exact(&mut signal).unwrap();
        assert_eq!(signal[0], b'g');
        if let Ok(job) = &job {
            let branch = r#""project":"shop/app","branch":"work""#;
            let payload = "c".repeat(4096);
            // Both stores use the same test-only native event counter.
            unsafe { ReceiptArm() };
            match job.as_str() {
                "write" => { publish("c"); }
                "create" => {
                    op("file.write", &format!(r#"{{{branch},"path":"/new","content":"{payload}"}}"#));
                }
                "delete" => { op("file.rm", &format!("{{{target}}}")); }
                "mkdir" => { op("file.mkdir", &format!(r#"{{{branch},"path":"/dir"}}"#)); }
                "rename" => { op("file.mv", &format!(r#"{{{branch},"from":"/hello","to":"/moved"}}"#)); }
                "copy" => { op("file.cp", &format!(r#"{{{target},"to":"/new"}}"#)); }
                "batch" => {
                    op("file.apply", &format!(r#"{{{branch},"changes":[{{"op":"write","path":"/hello","content":"{payload}"}},{{"op":"mkdir","path":"/dir"}}]}}"#));
                }
                "zero" | "shrink" => {
                    let keep = "b".repeat(if job == "zero" { 0 } else { 251 });
                    op("file.write", &format!(r#"{{{target},"content":"{keep}"}}"#));
                }
                "read" => { op("file.read", &format!(r#"{{{target},"at":"{first}"}}"#)); }
                "compact" => { op("store.compact", r#"{"store":"shop"}"#); }
                _ => panic!("unrecognized operation"),
            }
            unsafe { ReceiptReport() };
            return;
        }
        let third = publish("c");
        println!("confirmed {third}");
        std::io::stdout().flush().unwrap();
        std::io::stdin().read_exact(&mut signal).unwrap();
        panic!("writer exited without SIGKILL");
    }
    assert_eq!(args[1], "read");
    let read = |request: &str| {
        op("file.read", request).get("value").unwrap().get_text("text").unwrap().to_owned()
    };
    for (index, id) in args[3..].iter().enumerate() {
        let expected = ["a", "b", "c"][index].repeat(4096);
        assert_eq!(read(&format!(r#"{{{target},"at":"{id}"}}"#)), expected);
    }
    if let Ok(job) = job {
        let audit = op("store.verify", r#"{"store":"shop"}"#);
        let status = audit.get("value").unwrap().get_text("status");
        assert_eq!(status, Some("ok"), "store audit: {audit:?}");
        let list = |path: &str| {
            let reply = op("file.list", &format!(r#"{{"project":"shop/app","branch":"work","path":"{path}"}}"#));
            let Some(SdkValue::List(items)) = reply.get("value").unwrap().get("items") else {
                panic!("missing directory entries");
            };
            let mut names: Vec<_> = items.iter().map(|row| row.get_text("path").unwrap().to_owned()).collect();
            names.sort();
            names
        };
        let names = list("/");
        let contents = |path: &str| read(&format!(r#"{{"project":"shop/app","branch":"work","path":"{path}"}}"#));
        if names == ["/hello"] && contents("/hello") == "b".repeat(4096) {
            println!("old");
            return;
        }
        match job.as_str() {
            "delete" => assert!(names.is_empty()),
            "rename" => {
                assert_eq!(names, ["/moved"]);
                assert_eq!(contents("/moved"), "b".repeat(4096));
            }
            "create" | "copy" => {
                assert_eq!(names, ["/hello", "/new"]);
                assert_eq!(contents("/hello"), "b".repeat(4096));
                assert_eq!(contents("/new"), (if job == "copy" { "b" } else { "c" }).repeat(4096));
            }
            "mkdir" | "batch" => {
                assert_eq!(names, ["/dir", "/hello"]);
                assert!(list("/dir").is_empty());
                assert_eq!(contents("/hello"), (if job == "batch" { "c" } else { "b" }).repeat(4096));
            }
            "write" | "shrink" | "zero" => {
                assert_eq!(names, ["/hello"]);
                let expected = match job.as_str() {
                    "write" => "c".repeat(4096),
                    "shrink" => "b".repeat(251),
                    _ => String::new(),
                };
                assert_eq!(contents("/hello"), expected);
            }
            _ => panic!("unexpected live state"),
        }
        println!("new");
        return;
    }
    let live = read(&format!(r#"{{{target}}}"#));
    let changed = live == "c".repeat(4096);
    assert!(changed || (args.len() == 5 && live == "b".repeat(4096)));
    println!("{}", if changed { "new" } else { "old" });
}
