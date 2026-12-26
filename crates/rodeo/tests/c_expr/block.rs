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

fn statement(out: &mut String, s: &Stmt) {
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

fn block(out: &mut String, b: &Block) {
    record(out, b.span, "Block");
    for s in &b.stmts {
        statement(out, s);
    }
}

fn compare(probe: &Path, src: &str) {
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
}

fn compare_bodies(root: &Path, probe: &Path) {
    for file in [
        "benchmarks/rodeo/hello.rodeo",
        "benchmarks/rodeo/http.rodeo",
        "benchmarks/rodeo/workloads.rodeo",
        "cookbook/01-github-repos/main.rodeo",
        "cookbook/02-csv-report/main.rodeo",
        "cookbook/03-log-scan/main.rodeo",
        "cookbook/04-uptime-check/main.rodeo",
        "cookbook/05-dupe-finder/main.rodeo",
        "cookbook/06-git-stats/main.rodeo",
        "examples/git_head.rodeo",
        "examples/hello.rodeo",
        "examples/json_repo.rodeo",
        "examples/wordcount.rodeo",
    ] {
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
                compare(probe, &body);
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
    let tests = work.join("tests");
    build(&root, &["block.c", "tests/block.c"], &tests);
    assert!(Command::new(tests).status().unwrap().success());
    let probe = work.join("probe");
    build(&root, &["block.c", "tests/block_dump.c"], &probe);

    compare_bodies(&root, &probe);
    for src in [
        "{}",
        "{\n// 🐴\r\nlet x: ![T] = make<T>(\"🐴\")\r\nvar b: bool = false\nx[2].a = 1\nreturn}",
        "{if flag {} else if ok() { return x } else { f() }}",
        "{if row { k: 1 }\nlet r: Row = Row { k: 1 }}",
        "{while active { if done {break} else {continue} }}",
        "{for i: i64 in 1 + a..xs.len() where i > 2 { xs[i] = i }}",
        "{for x: T in items where x.ready { ping(x) }}",
        "{match val { Pair(\nx: i64,\ny: !T,\n) => n = x, None => return 0,\n_ => { return } }}",
        "{match x { true => y false => z, None() => f(), }}",
        "{match y {}}",
        "{match x { true => break, false => continue, _ => { return } }\nf()}",
        "{let n: i64 = match x { true => 1, false => 2 }\nreturn n}",
        "{let z: T = f(match x { _ => 0 })?\nvar missing = 2\nreturn}",
        "x",
        "{return",
        "{a b\nlet : i64 = 1\nvar n = false\nlet value: i64 3\nreturn}",
        "{let long_binding_name = 1\nif ok\nwhile x\nreturn}",
        "{for 1\nfor v in xs\nfor z: i64 xs\nreturn}",
        "{match x\nreturn}",
        "{match x { Ok(v: i64) > 1\nreturn}",
        "{match x { Ok(v: i64) = 1\nreturn}",
        "{match x { _ => return 1",
        "{match x { Pair(1) => 2\nreturn}",
        "{match x { Pair(x: T, y) => 2\nreturn}",
        "{match x { Pair(x: T => 2\nreturn}",
        "{match x { 0 => 1\nreturn}",
        "{let bad: [T = 1\nf(x. )\nprint(\"🐴\") foo\nreturn}",
    ] {
        compare(&probe, src);
    }

    std::thread::Builder::new()
        .stack_size(32 * 1024 * 1024)
        .spawn(move || {
            for n in [252, 253, 254] {
                let prefix = "!".repeat(n);
                compare(&probe, &format!("{{{prefix}x\nreturn}}"));
                compare(&probe, &format!("{{if {prefix}x {{}}\nreturn}}"));
            }
            // Recovery after a rejected nesting entry reduces the remaining budget.
            let too_deep = "!".repeat(254);
            let at_limit = "!".repeat(253);
            compare(&probe, &format!("{{{too_deep}x\n{at_limit}x\nreturn}}"));
            let opens = "if x {".repeat(255);
            let closes = "}".repeat(256);
            for stmt in ["return", "f()"] {
                compare(&probe, &format!("{{{opens}{stmt}{closes}"));
            }
        })
        .unwrap()
        .join()
        .unwrap();
    fs::remove_dir_all(work).unwrap();
}
