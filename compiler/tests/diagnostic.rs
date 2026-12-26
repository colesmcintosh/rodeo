// Standalone oracle for diagnostic.c. Reference e7d86308cdbdfdaebd032302244830ae95ac5271.
#[allow(dead_code)]
#[path = "../../crates/rodeo/src/diag.rs"]
mod diag;
#[allow(dead_code)]
#[path = "../../crates/rodeo/src/span.rs"]
mod span;

use diag::Diagnostic;
use span::Span;

fn compare(ds: &[Diagnostic]) {
    print!(
        "{}{}",
        diag::render_human(ds),
        diag::render_json("root\0\"", ds)
    );
}

fn main() {
    compare(&[]);
    let controls: String = ('\0'..='\x1f').chain('\x7f'..='\u{9f}').collect();
    let first = Diagnostic::error(
        "E\0\"",
        "f\n\\",
        Span {
            start: 8,
            end: 10,
            start_line: 12,
            start_col: 3,
            end_line: 13,
            end_col: 4,
        },
        controls,
        "\"\\/\u{a0}\u{2028}🐎\u{10ffff}",
    )
    .with_expected_actual("", "x\0y");
    let mut ds = vec![first; 5];
    ds[1].span.start += 1;
    ds[1].expected = None;
    ds[2].file = "ignored".into();
    ds[2].expected = Some("ignored".into());
    ds[2].actual = Some("ignored".into());
    ds[3].span.end += 1;
    ds[3].actual = None;
    ds[4].message.clear();
    ds[4].expected = None;
    ds[4].actual = None;
    compare(&ds);
}
