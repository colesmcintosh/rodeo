use crate::span::Span;
use std::fmt::Write as _;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Severity {
    Error,
}

impl Severity {
    pub fn as_str(self) -> &'static str {
        match self {
            Severity::Error => "error",
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Diagnostic {
    pub code: &'static str,
    pub severity: Severity,
    pub file: String,
    pub span: Span,
    pub message: String,
    pub expected: Option<String>,
    pub actual: Option<String>,
    pub fix: String,
}

impl Diagnostic {
    pub fn error(
        code: &'static str,
        file: impl Into<String>,
        span: Span,
        message: impl Into<String>,
        fix: impl Into<String>,
    ) -> Self {
        Self {
            code,
            severity: Severity::Error,
            file: file.into(),
            span,
            message: message.into(),
            expected: None,
            actual: None,
            fix: fix.into(),
        }
    }

    pub fn with_expected_actual(
        mut self,
        expected: impl Into<String>,
        actual: impl Into<String>,
    ) -> Self {
        self.expected = Some(expected.into());
        self.actual = Some(actual.into());
        self
    }
}

pub fn dedupe(diags: &[Diagnostic]) -> Vec<Diagnostic> {
    let mut out = Vec::new();
    for d in diags {
        if out.iter().any(|prev: &Diagnostic| {
            prev.code == d.code
                && prev.span == d.span
                && prev.message == d.message
                && prev.fix == d.fix
        }) {
            continue;
        }
        out.push(d.clone());
    }
    out
}

pub fn render_human(diags: &[Diagnostic]) -> String {
    let diags = dedupe(diags);
    let mut out = String::new();
    for d in &diags {
        let _ = writeln!(out, "{}[{}]: {}", d.severity.as_str(), d.code, d.message);
        let _ = writeln!(
            out,
            "  --> {}:{}:{}",
            d.file, d.span.start_line, d.span.start_col
        );
        if let (Some(expected), Some(actual)) = (&d.expected, &d.actual) {
            let _ = writeln!(out, "  expected {expected}, got {actual}");
        }
        let _ = writeln!(out, "  fix: {}", d.fix);
    }
    out
}

pub fn render_json(file: &str, diags: &[Diagnostic]) -> String {
    let diags = dedupe(diags);
    let mut out = String::from("{\n  \"ok\": ");
    out.push_str(if diags.is_empty() { "true" } else { "false" });
    out.push_str(",\n  \"file\": ");
    push_json_string(&mut out, file);
    out.push_str(",\n  \"diagnostics\": [");
    for (i, d) in diags.iter().enumerate() {
        if i > 0 {
            out.push(',');
        }
        out.push_str("\n    {\n      \"code\": ");
        push_json_string(&mut out, d.code);
        out.push_str(",\n      \"severity\": ");
        push_json_string(&mut out, d.severity.as_str());
        out.push_str(",\n      \"span\": { \"file\": ");
        push_json_string(&mut out, &d.file);
        let _ = write!(
            out,
            ", \"start_line\": {}, \"start_col\": {}, \"end_line\": {}, \"end_col\": {} }}",
            d.span.start_line, d.span.start_col, d.span.end_line, d.span.end_col
        );
        out.push_str(",\n      \"message\": ");
        push_json_string(&mut out, &d.message);
        out.push_str(",\n      \"expected\": ");
        match &d.expected {
            Some(v) => push_json_string(&mut out, v),
            None => out.push_str("null"),
        }
        out.push_str(",\n      \"actual\": ");
        match &d.actual {
            Some(v) => push_json_string(&mut out, v),
            None => out.push_str("null"),
        }
        out.push_str(",\n      \"fix\": ");
        push_json_string(&mut out, &d.fix);
        out.push_str("\n    }");
    }
    if !diags.is_empty() {
        out.push('\n');
        out.push_str("  ");
    }
    out.push_str("]\n}\n");
    out
}

fn push_json_string(out: &mut String, s: &str) {
    out.push('"');
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if c.is_control() => {
                let _ = write!(out, "\\u{:04x}", c as u32);
            }
            c => out.push(c),
        }
    }
    out.push('"');
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn json_escapes_message() {
        let d = Diagnostic::error("E0001", "a.rodeo", Span::dummy(), "bad \"quote\"", "fix it");
        let json = render_json("a.rodeo", &[d]);
        assert!(json.contains("\\\"quote\\\""));
        assert!(json.contains("\"ok\": false"));
    }
}
