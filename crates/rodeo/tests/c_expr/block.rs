use super::{build, check_probe, record, tree, ty};
use rodeo::ast::{ArmBody, Block, ElseBranch, ForIter, Item, Pattern, Stmt};
use std::fmt::Write;
use std::fs;
use std::path::Path;
use std::process::Command;

fn pattern(out: &mut String, p: &Pattern) {
    match p {
        Pattern::Wildcard { span } => record(out, *span, "Wildcard"),
        Pattern::Bool { value, span } => record(out, *span, &value.to_string()),
        Pattern::Variant {
            name,
            binding,
            span,
        } => {
            record(out, *span, &format!("Variant {name}"));
            for (id, t) in binding {
                writeln!(out, "Payload {id}").unwrap();
                ty(out, t);
            }
        }
    }
}

pub(super) fn statement(out: &mut String, s: &Stmt) {
    match s {
        Stmt::Let {
            mutable,
            name,
            ty: t,
            value,
            span,
        } => {
            let tag = if *mutable { "Var" } else { "Let" };
            record(out, *span, &format!("{tag} {name}"));
            ty(out, t);
            tree(out, value);
        }
        Stmt::Assign {
            target,
            value,
            span,
        } => {
            record(out, *span, "Assign");
            tree(out, target);
            tree(out, value);
        }
        Stmt::Return { value, span } => {
            record(out, *span, "Return");
            if let Some(e) = value {
                tree(out, e);
            }
        }
        Stmt::Break { span } => record(out, *span, "Break"),
        Stmt::Continue { span } => record(out, *span, "Continue"),
        Stmt::If {
            cond,
            then_block,
            else_branch,
            span,
        } => {
            record(out, *span, "If");
            tree(out, cond);
            block(out, then_block);
            match else_branch {
                Some(ElseBranch::Else(b)) => block(out, b),
                Some(ElseBranch::ElseIf(s)) => statement(out, s),
                None => {}
            }
        }
        Stmt::While { cond, body, span } => {
            record(out, *span, "While");
            tree(out, cond);
            block(out, body);
        }
        Stmt::For {
            name,
            ty: t,
            iter,
            filter,
            body,
            span,
        } => {
            record(out, *span, &format!("For {name}"));
            ty(out, t);
            match iter {
                ForIter::Expr(e) => tree(out, e),
                ForIter::Range { start, end, span } => {
                    record(out, *span, "Range");
                    tree(out, start);
                    tree(out, end);
                }
            }
            if let Some(e) = filter {
                tree(out, e);
            }
            block(out, body);
        }
        Stmt::Match {
            scrutinee,
            arms,
            span,
        } => {
            record(out, *span, "Match");
            tree(out, scrutinee);
            for a in arms {
                record(out, a.span, "Arm");
                pattern(out, &a.pattern);
                match &a.body {
                    ArmBody::Expr(e) => {
                        record(out, e.span, "Expr");
                        tree(out, e);
                    }
                    ArmBody::Block(b) => block(out, b),
                    ArmBody::Stmt(s) => statement(out, s),
                }
            }
        }
        Stmt::Expr { expr, span } => {
            record(out, *span, "Expr");
            tree(out, expr);
        }
    }
}

pub(super) fn block(out: &mut String, b: &Block) {
    record(out, b.span, "Block");
    for s in &b.stmts {
        statement(out, s);
    }
}

struct Scratch<'a>(&'a Path);

impl Drop for Scratch<'_> {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(self.0);
    }
}

fn compare(probe: &Path, src: &str, transcript: &mut String) -> i32 {
    // Prefix tokens only. The block keeps its own scalar offsets and columns.
    let lexed = rodeo::lexer::lex("block", src);
    assert!(lexed.diagnostics.is_empty(), "{src:?}");
    let mut tokens = rodeo::lexer::lex("block", "fn main() -> void ").tokens;
    tokens.pop();
    tokens.extend(lexed.tokens);
    let parsed = rodeo::parser::parse("block", tokens);
    let mut expected = String::new();
    if let Some(Item::Fn(f)) = parsed.program.items.first() {
        block(&mut expected, &f.body);
    }
    let status = i32::from(!parsed.diagnostics.is_empty());
    for d in parsed.diagnostics {
        let tag = format!("{}\t{}\t{}", d.code, d.message, d.fix);
        record(&mut expected, d.span, &tag);
    }
    check_probe(probe, src, &expected, status);
    // Pin the native corpus to the Rust parser's own records.
    write!(transcript, "{src}\0{status}\0{expected}\0").unwrap();
    status
}

fn compare_bodies(root: &Path, probe: &Path, transcript: &mut String) {
    for file in super::FILES.lines() {
        let src = fs::read_to_string(root.join(file)).unwrap();
        let lexed = rodeo::lexer::lex(file, &src);
        assert!(lexed.diagnostics.is_empty(), "{file}");
        let parsed = rodeo::parser::parse(file, lexed.tokens);
        assert!(parsed.diagnostics.is_empty(), "{file}");
        let chars: Vec<char> = src.chars().collect();
        for item in parsed.program.items {
            if let Item::Fn(f) = item {
                let s = f.body.span;
                let body: String = chars[s.start..s.end].iter().collect();
                compare(probe, &body, transcript);
            }
        }
    }
}

#[test]
fn c_blocks_match_reference() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let work = std::env::temp_dir().join(format!("rodeo-block-{}-{now}", std::process::id()));
    fs::create_dir(&work).unwrap();
    let _cleanup = Scratch(&work);
    let mut transcript = String::new();
    let tests = work.join("tests");
    build(&root, &["block.c", "tests/block.c"], &tests);
    assert!(Command::new(tests).status().unwrap().success());
    let probe = work.join("probe");
    build(&root, &["block.c", "tests/block_dump.c"], &probe);

    compare_bodies(&root, &probe, &mut transcript);
    for line in include_str!("block_cases.txt").lines() {
        let (want, source) = line.split_once(':').unwrap();
        let src = source.replace(r"\r", "\r").replace(r"\n", "\n");
        let status = compare(&probe, &src, &mut transcript);
        assert_eq!(status, want.parse::<i32>().unwrap(), "{src:?}");
    }

    let transcript = std::thread::Builder::new()
        .stack_size(32 * 1024 * 1024)
        .spawn(move || {
            for n in [252, 253, 254] {
                let prefix = "!".repeat(n);
                let src = format!("{{{prefix}x\nreturn}}");
                compare(&probe, &src, &mut transcript);
                let src = format!("{{if {prefix}x {{}}\nreturn}}");
                compare(&probe, &src, &mut transcript);
            }
            // Recovery after a rejected nesting entry reduces the remaining budget.
            let too_deep = "!".repeat(254);
            let at_limit = "!".repeat(253);
            let src = format!("{{{too_deep}x\n{at_limit}x\nreturn}}");
            compare(&probe, &src, &mut transcript);
            let opens = "if x {".repeat(255);
            let closes = "}".repeat(256);
            for stmt in ["return", "f()"] {
                let src = format!("{{{opens}{stmt}{closes}");
                compare(&probe, &src, &mut transcript);
            }
            transcript
        })
        .unwrap()
        .join()
        .unwrap();

    fs::write(work.join("block.out"), transcript).unwrap();
    let manifest = root.join("crates/rodeo/tests/c_expr/block.sha256");
    let verify = |tool: &str, args: &[&str]| {
        Command::new(tool)
            .args(args)
            .arg("-c")
            .arg(&manifest)
            .current_dir(&work)
            .status()
    };
    let result = verify("sha256sum", &[]).or_else(|_| verify("shasum", &["-a", "256"]));
    assert!(result.unwrap().success());
}
