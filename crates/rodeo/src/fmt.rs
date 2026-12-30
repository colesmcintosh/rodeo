use crate::ast::*;
use crate::lexer::DurationUnit;
use std::fmt::Write as _;

pub fn format_program(program: &Program) -> String {
    let mut out = String::new();
    for (i, item) in program.items.iter().enumerate() {
        if i > 0 {
            out.push('\n');
        }
        match item {
            Item::Struct(s) => format_struct(&mut out, s),
            Item::Enum(e) => format_enum(&mut out, e),
            Item::Fn(f) => format_fn(&mut out, f),
        }
    }
    if !out.ends_with('\n') {
        out.push('\n');
    }
    out
}

fn format_struct(out: &mut String, s: &StructDecl) {
    let _ = write!(out, "struct {} {{", s.name);
    for (i, f) in s.fields.iter().enumerate() {
        if i > 0 {
            out.push(',');
        }
        let _ = write!(out, " {}: {}", f.name, format_type(&f.ty));
    }
    if !s.fields.is_empty() {
        out.push(' ');
    }
    out.push_str("}\n");
}

fn format_enum(out: &mut String, e: &EnumDecl) {
    let _ = write!(out, "enum {} {{", e.name);
    for (i, v) in e.variants.iter().enumerate() {
        if i > 0 {
            out.push(',');
        }
        let _ = write!(out, " {}", v.name);
        if !v.payload.is_empty() {
            let fields = v
                .payload
                .iter()
                .map(|p| format!("{}: {}", p.name, format_type(&p.ty)))
                .collect::<Vec<_>>()
                .join(", ");
            let _ = write!(out, "({fields})");
        }
    }
    if !e.variants.is_empty() {
        out.push(' ');
    }
    out.push_str("}\n");
}

fn format_fn(out: &mut String, f: &FnDecl) {
    let _ = write!(out, "fn {}(", f.name);
    for (i, p) in f.params.iter().enumerate() {
        if i > 0 {
            out.push_str(", ");
        }
        let _ = write!(out, "{}: {}", p.name, format_type(&p.ty));
    }
    let _ = writeln!(out, ") -> {} {{", format_type(&f.ret));
    format_block(out, &f.body, 1);
    out.push_str("}\n");
}

fn format_block(out: &mut String, block: &Block, indent: usize) {
    for stmt in &block.stmts {
        format_stmt(out, stmt, indent);
    }
}

fn format_stmt(out: &mut String, stmt: &Stmt, indent: usize) {
    let pad = "    ".repeat(indent);
    match stmt {
        Stmt::Let {
            mutable,
            name,
            ty,
            value,
            ..
        } => {
            let _ = writeln!(
                out,
                "{pad}{} {name}: {} = {}",
                if *mutable { "var" } else { "let" },
                format_type(ty),
                format_expr(value)
            );
        }
        Stmt::Assign { target, value, .. } => {
            let _ = writeln!(out, "{pad}{} = {}", format_expr(target), format_expr(value));
        }
        Stmt::Return { value, .. } => {
            if let Some(v) = value {
                let _ = writeln!(out, "{pad}return {}", format_expr(v));
            } else {
                let _ = writeln!(out, "{pad}return");
            }
        }
        Stmt::Break { .. } => {
            let _ = writeln!(out, "{pad}break");
        }
        Stmt::Continue { .. } => {
            let _ = writeln!(out, "{pad}continue");
        }
        Stmt::If {
            cond,
            then_block,
            else_branch,
            ..
        } => {
            let _ = writeln!(out, "{pad}if {} {{", format_expr(cond));
            format_block(out, then_block, indent + 1);
            match else_branch {
                Some(ElseBranch::Else(b)) => {
                    let _ = writeln!(out, "{pad}}} else {{");
                    format_block(out, b, indent + 1);
                    let _ = writeln!(out, "{pad}}}");
                }
                Some(ElseBranch::ElseIf(s)) => {
                    let _ = write!(out, "{pad}}} else ");
                    let mut nested = String::new();
                    format_stmt(&mut nested, s, 0);
                    out.push_str(nested.trim_start());
                }
                None => {
                    let _ = writeln!(out, "{pad}}}");
                }
            }
        }
        Stmt::While { cond, body, .. } => {
            let _ = writeln!(out, "{pad}while {} {{", format_expr(cond));
            format_block(out, body, indent + 1);
            let _ = writeln!(out, "{pad}}}");
        }
        Stmt::For {
            name,
            ty,
            iter,
            filter,
            body,
            ..
        } => {
            let iter_s = match iter {
                ForIter::Expr(e) => format_expr(e),
                ForIter::Range { start, end, .. } => {
                    format!("{}..{}", format_expr(start), format_expr(end))
                }
            };
            let _ = write!(out, "{pad}for {name}: {} in {iter_s}", format_type(ty));
            if let Some(f) = filter {
                let _ = write!(out, " where {}", format_expr(f));
            }
            out.push_str(" {\n");
            format_block(out, body, indent + 1);
            let _ = writeln!(out, "{pad}}}");
        }
        Stmt::Match {
            scrutinee, arms, ..
        } => {
            let _ = writeln!(out, "{pad}match {} {{", format_expr(scrutinee));
            for arm in arms {
                let _ = write!(out, "{pad}    {} => ", format_pattern(&arm.pattern));
                match &arm.body {
                    ArmBody::Expr(e) => {
                        let _ = writeln!(out, "{}", format_expr(e));
                    }
                    ArmBody::Block(b) => {
                        out.push_str("{\n");
                        format_block(out, b, indent + 2);
                        let _ = writeln!(out, "{pad}    }}");
                    }
                    ArmBody::Stmt(s) => {
                        let mut nested = String::new();
                        format_stmt(&mut nested, s, 0);
                        out.push_str(nested.trim_start());
                    }
                }
            }
            let _ = writeln!(out, "{pad}}}");
        }
        Stmt::Expr { expr, .. } => {
            let _ = writeln!(out, "{pad}{}", format_expr(expr));
        }
    }
}

fn format_pattern(p: &Pattern) -> String {
    match p {
        Pattern::Wildcard { .. } => "_".into(),
        Pattern::Bool { value, .. } => value.to_string(),
        Pattern::Variant { name, binding, .. } => {
            if binding.is_empty() {
                name.clone()
            } else {
                let fields = binding
                    .iter()
                    .map(|(b, ty)| format!("{b}: {}", format_type(ty)))
                    .collect::<Vec<_>>()
                    .join(", ");
                format!("{name}({fields})")
            }
        }
    }
}

fn format_expr(expr: &Expr) -> String {
    match &expr.kind {
        ExprKind::Int(v) => v.to_string(),
        ExprKind::Float(v, raw) => {
            if !v.is_finite() {
                raw.clone()
            } else {
                let s = v.to_string();
                if s.contains('.') {
                    s
                } else {
                    format!("{s}.0")
                }
            }
        }
        ExprKind::Bool(v) => v.to_string(),
        ExprKind::Str(s) => format!("\"{}\"", escape_str(s)),
        ExprKind::Duration { amount, unit } => {
            format!("{amount}{}", unit_str(*unit))
        }
        ExprKind::Ident(n) => n.clone(),
        ExprKind::List(items) => {
            let inner = items.iter().map(format_expr).collect::<Vec<_>>().join(", ");
            format!("[{inner}]")
        }
        ExprKind::Map(entries) => {
            let inner = entries
                .iter()
                .map(|(k, v)| format!("{}: {}", format_expr(k), format_expr(v)))
                .collect::<Vec<_>>()
                .join(", ");
            format!("{{{inner}}}")
        }
        ExprKind::StructLit { name, fields } => {
            let inner = fields
                .iter()
                .map(|(n, v)| format!("{n}: {}", format_expr(v)))
                .collect::<Vec<_>>()
                .join(", ");
            format!("{name} {{ {inner} }}")
        }
        ExprKind::Unary { op, expr } => {
            let op = match op {
                UnaryOp::Neg => "-",
                UnaryOp::Not => "!",
            };
            format!("{op}{}", format_expr(expr))
        }
        ExprKind::Binary { op, left, right } => {
            format!(
                "{} {} {}",
                format_expr(left),
                bin_str(*op),
                format_expr(right)
            )
        }
        ExprKind::Call {
            callee,
            type_args,
            args,
        } => {
            let mut s = format_expr(callee);
            if !type_args.is_empty() {
                s.push('<');
                s.push_str(
                    &type_args
                        .iter()
                        .map(format_type)
                        .collect::<Vec<_>>()
                        .join(", "),
                );
                s.push('>');
            }
            s.push('(');
            s.push_str(
                &args
                    .iter()
                    .map(|a| {
                        if let Some(n) = &a.name {
                            format!("{n}: {}", format_expr(&a.value))
                        } else {
                            format_expr(&a.value)
                        }
                    })
                    .collect::<Vec<_>>()
                    .join(", "),
            );
            s.push(')');
            s
        }
        ExprKind::Field { base, name } => format!("{}.{}", format_expr(base), name),
        ExprKind::Index { base, index } => format!("{}[{}]", format_expr(base), format_expr(index)),
        ExprKind::Try { expr } => format!("{}?", format_expr(expr)),
        ExprKind::Group(inner) => format!("({})", format_expr(inner)),
    }
}

pub fn format_type(ty: &Type) -> String {
    match &ty.kind {
        TypeKind::List(inner) => format!("[{}]", format_type(inner)),
        TypeKind::Map { key, value } => format!("{{{}: {}}}", format_type(key), format_type(value)),
        TypeKind::Result(inner) => format!("!{}", format_type(inner)),
        TypeKind::Named { name, args } => {
            if args.is_empty() {
                name.clone()
            } else {
                format!(
                    "{name}<{}>",
                    args.iter().map(format_type).collect::<Vec<_>>().join(", ")
                )
            }
        }
    }
}

fn escape_str(s: &str) -> String {
    let mut out = String::new();
    for c in s.chars() {
        match c {
            '\\' => out.push_str("\\\\"),
            '"' => out.push_str("\\\""),
            '\n' => out.push_str("\\n"),
            '\t' => out.push_str("\\t"),
            '\r' => out.push_str("\\r"),
            '{' => out.push('{'),
            '}' => out.push('}'),
            '\u{1}' => out.push_str("\\{"),
            '\u{2}' => out.push_str("\\}"),
            c => out.push(c),
        }
    }
    out
}

fn unit_str(unit: DurationUnit) -> &'static str {
    unit.as_str()
}

fn bin_str(op: BinaryOp) -> &'static str {
    match op {
        BinaryOp::Add => "+",
        BinaryOp::Sub => "-",
        BinaryOp::Mul => "*",
        BinaryOp::Div => "/",
        BinaryOp::Rem => "%",
        BinaryOp::Eq => "==",
        BinaryOp::Ne => "!=",
        BinaryOp::Lt => "<",
        BinaryOp::Le => "<=",
        BinaryOp::Gt => ">",
        BinaryOp::Ge => ">=",
        BinaryOp::And => "&&",
        BinaryOp::Or => "||",
    }
}

pub fn format_source(file: &str, source: &str) -> Result<String, Vec<crate::diag::Diagnostic>> {
    let lexed = crate::lexer::lex(file, source);
    let parsed = crate::parser::parse(file, lexed.tokens);
    let mut diags = lexed.diagnostics;
    diags.extend(parsed.diagnostics);
    if !diags.is_empty() {
        return Err(diags);
    }
    Ok(format_program(&parsed.program))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn formats_hello() {
        let src = "fn main() -> !void {\nprint(\"hello\")\n}\n";
        let out = format_source("t.rodeo", src).unwrap();
        assert_eq!(out, "fn main() -> !void {\n    print(\"hello\")\n}\n");
    }

    #[test]
    fn keeps_interpolation_braces() {
        let src =
            "fn main() -> !void {\n    let lines: i64 = 2\n    print(\"lines: {lines}\")\n}\n";
        let out = format_source("t.rodeo", src).unwrap();
        assert!(out.contains("print(\"lines: {lines}\")"), "{out}");
        assert!(!out.contains("\\{lines\\}"), "{out}");
        let again = format_source("t.rodeo", &out).unwrap();
        assert_eq!(out, again);
    }

    #[test]
    fn keeps_escaped_literal_braces() {
        let src = "fn main() -> !void {\n    print(\"\\{ok\\}\")\n}\n";
        let out = format_source("t.rodeo", src).unwrap();
        assert!(out.contains("\\{ok\\}"), "{out}");
    }

    #[test]
    fn overflow_float_keeps_parseable_spelling() {
        let digits = "9".repeat(310);
        let src = format!(
            "fn main() -> void {{\n    let x: f64 = {digits}.0\n    let y: f64 = -{digits}.0\n}}\n"
        );
        let out = format_source("t.rodeo", &src).unwrap();
        assert!(
            out.contains(&format!("{digits}.0")),
            "overflow float spelling was rewritten: {out}"
        );
        assert!(!out.contains("inf"), "{out}");
        let again = format_source("t.rodeo", &out).unwrap();
        assert_eq!(out, again);
        let (diags, _) = crate::check::compile_check("t.rodeo", &out);
        assert!(diags.is_empty(), "{diags:?}");
    }
}
