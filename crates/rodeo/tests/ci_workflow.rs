#[test]
fn ci_workflow_pins_actions_and_limits_permissions() {
    let workflow = include_str!("../../../.github/workflows/ci.yml");
    assert!(
        workflow.contains("permissions:\n  contents: read"),
        "CI should default to read-only contents"
    );
    assert!(
        !workflow.contains("pull_request_target"),
        "CI must not run untrusted pull_request_target jobs"
    );
    for unpinned in [
        "actions/checkout@v",
        "dtolnay/rust-toolchain@stable",
        "dtolnay/rust-toolchain@1.85.1",
        "Swatinem/rust-cache@v",
    ] {
        assert!(
            !workflow.contains(unpinned),
            "CI still uses a mutable action ref {unpinned}"
        );
    }
    assert!(workflow.contains("persist-credentials: false"));
    assert_eq!(
        workflow
            .matches("actions/checkout@3d3c42e5aac5ba805825da76410c181273ba90b1")
            .count(),
        2
    );
}
