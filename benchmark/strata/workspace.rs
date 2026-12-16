//! Use the upstream fixture defaults or the original fixed-cache comparison.
use crate::harness::Bench;

/// Keep both comparison policies available without editing the external checkout.
pub fn open(tag: &str) -> Bench {
    if std::env::var_os("STRATA_LAYER_DEFAULTS").is_some() {
        Bench::new(tag)
    } else {
        Bench::with_cache(tag, 128 << 20)
    }
}
