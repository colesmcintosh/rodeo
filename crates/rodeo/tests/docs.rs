//! SPEC.md and llms.txt must name shipped limits that live as constants in code.

const SPEC: &str = include_str!("../../../SPEC.md");
const LLMS: &str = include_str!("../../../llms.txt");
const RUNTIME: &str = include_str!("../runtime/rodeo_rt.c");
const DRIVER: &str = include_str!("../src/driver.rs");

fn assigned_u32(src: &str, name: &str) -> u32 {
    let marker = format!("{name} = ");
    let rest = src
        .split(&marker)
        .nth(1)
        .unwrap_or_else(|| panic!("missing {name}"));
    rest.chars()
        .take_while(|c| c.is_ascii_digit())
        .collect::<String>()
        .parse()
        .unwrap_or_else(|_| panic!("non-numeric {name}"))
}

fn comma_u32(src: &str, name: &str) -> u32 {
    let rest = src
        .split(name)
        .nth(1)
        .unwrap_or_else(|| panic!("missing {name}"));
    rest.chars()
        .skip_while(|c| !c.is_ascii_digit())
        .take_while(|c| c.is_ascii_digit())
        .collect::<String>()
        .parse()
        .unwrap_or_else(|_| panic!("non-numeric {name}"))
}

#[test]
fn json_parse_nesting_cap_matches_runtime() {
    let depth = assigned_u32(RUNTIME, "JSON_MAX_DEPTH");
    let phrase = format!("capped at {depth}");
    assert!(SPEC.contains(&phrase), "SPEC.md should document {phrase}");
    assert!(LLMS.contains(&phrase), "llms.txt should document {phrase}");
    assert!(SPEC.contains("json: nesting is too deep"));
}

#[test]
fn http_allows_only_http_and_https_and_caps_redirects() {
    let hops = comma_u32(RUNTIME, "CURLOPT_MAXREDIRS");
    let phrase = format!("at most {hops} hops");
    assert!(SPEC.contains("Requests and redirects are limited to `http` and `https`."));
    assert!(SPEC.contains(&phrase), "SPEC.md should document {phrase}");
    assert!(LLMS.contains("Only http and https URLs are allowed."));
    assert!(LLMS.contains(&phrase), "llms.txt should document {phrase}");
    assert!(
        !LLMS.contains("redirect handling unspecified"),
        "llms.txt still says redirect handling is unspecified"
    );
}

#[test]
fn rodeocache_override_requires_a_private_directory() {
    assert!(DRIVER.contains("RODEO_CACHE"));
    assert!(DRIVER.contains("ensure_private_cache_dir"));
    assert!(DRIVER.contains("mode(0o700)"));
    assert!(SPEC.contains("`RODEO_CACHE` overrides that path and must be a private directory"));
    assert!(SPEC.contains("mode `0700`"));
    assert!(
        LLMS.contains("`RODEO_CACHE` overrides the compile cache and must be a private directory")
    );
}

#[test]
fn remainder_is_i64_only() {
    assert!(
        RUNTIME.contains("% needs i64 operands"),
        "runtime should reject non-i64 remainder"
    );
    assert!(
        SPEC.contains("`%` is remainder on `i64` only"),
        "SPEC.md should document i64-only remainder"
    );
    assert!(
        LLMS.contains("`%` is remainder on `i64` only"),
        "llms.txt should document i64-only remainder"
    );
}

#[test]
fn paths_with_interior_nul_abort() {
    assert!(RUNTIME.contains("string contains an interior NUL"));
    assert!(SPEC.contains("A path with an interior NUL byte aborts."));
    assert!(LLMS.contains("A path with an interior NUL byte aborts."));
}
