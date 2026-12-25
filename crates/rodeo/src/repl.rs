//! Interactive session: accumulate definitions and bindings, type-check in context.

use crate::ast::*;
use crate::check::check_repl;
use crate::diag::Diagnostic;
use crate::lexer;
use crate::parser::{self, ReplInput};
use crate::span::Span;
use crate::types::Ty;

const REPL_FILE: &str = "<saddle>";

/// A live REPL session. Failed inputs are not committed.
#[derive(Debug, Clone, Default)]
pub struct Session {
    items: Vec<Item>,
    item_sources: Vec<String>,
    /// Original successful statement and expression sources, in order.
    body_sources: Vec<String>,
    bindings: Vec<Binding>,
}

#[derive(Debug, Clone)]
struct Binding {
    name: String,
    ty: Ty,
    ty_ast: Type,
    mutable: bool,
    /// Literal used to restore this binding. Placeholders until a snapshot exists.
    literal: String,
}

/// Result of type-checking one input against the current session.
#[derive(Debug, Clone)]
pub struct TypedInput {
    pub source: String,
    pub kind: InputKind,
    pub expr_ty: Option<Ty>,
    pub diagnostics: Vec<Diagnostic>,
}

#[derive(Debug, Clone, PartialEq)]
pub enum InputKind {
    Empty,
    Item,
    Stmt,
    Expr,
}

impl Session {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn items(&self) -> &[Item] {
        &self.items
    }

    pub fn item_sources(&self) -> &[String] {
        &self.item_sources
    }

    pub fn body_sources(&self) -> &[String] {
        &self.body_sources
    }

    pub fn binding_names(&self) -> Vec<(String, String, bool)> {
        self.bindings
            .iter()
            .map(|b| (b.name.clone(), b.ty.to_string(), b.mutable))
            .collect()
    }

    pub fn reset(&mut self) {
        *self = Self::default();
    }

    /// Type-check `source` in this session without committing it.
    pub fn check_input(&self, source: &str) -> TypedInput {
        let trimmed = source.trim();
        if trimmed.is_empty() {
            return TypedInput {
                source: source.to_string(),
                kind: InputKind::Empty,
                expr_ty: None,
                diagnostics: Vec::new(),
            };
        }

        let lexed = lexer::lex(REPL_FILE, source);
        if !lexed.diagnostics.is_empty() {
            return TypedInput {
                source: source.to_string(),
                kind: InputKind::Stmt,
                expr_ty: None,
                diagnostics: lexed.diagnostics,
            };
        }
        let parsed = parser::parse_repl(REPL_FILE, lexed.tokens);
        if !parsed.diagnostics.is_empty() {
            return TypedInput {
                source: source.to_string(),
                kind: InputKind::Stmt,
                expr_ty: None,
                diagnostics: parsed.diagnostics,
            };
        }

        match parsed.input {
            ReplInput::Empty => TypedInput {
                source: source.to_string(),
                kind: InputKind::Empty,
                expr_ty: None,
                diagnostics: Vec::new(),
            },
            ReplInput::Item(item) => self.check_item(source, item),
            ReplInput::Stmt(stmt) => self.check_stmt(source, stmt),
        }
    }

    /// Commit a previously checked input. Call only when `diagnostics` is empty.
    pub fn commit(
        &mut self,
        typed: &TypedInput,
        parsed_item: Option<Item>,
        new_binding: Option<(String, Type, bool)>,
    ) {
        match typed.kind {
            InputKind::Empty => {}
            InputKind::Item => {
                if let Some(item) = parsed_item {
                    self.items.push(item);
                    self.item_sources.push(typed.source.trim().to_string());
                }
            }
            InputKind::Stmt | InputKind::Expr => {
                self.body_sources.push(typed.source.trim().to_string());
                if let Some((name, ty_ast, mutable)) = new_binding {
                    let ty = resolve_ty(&ty_ast, &self.items);
                    let literal = placeholder_literal(&ty, &self.items);
                    self.bindings.push(Binding {
                        name,
                        ty,
                        ty_ast,
                        mutable,
                        literal,
                    });
                }
            }
        }
    }

    /// Parse again and commit after a successful check. Used by the REPL loop.
    pub fn accept(&mut self, typed: &TypedInput) {
        if !typed.diagnostics.is_empty() || typed.kind == InputKind::Empty {
            return;
        }
        let lexed = lexer::lex(REPL_FILE, &typed.source);
        let parsed = parser::parse_repl(REPL_FILE, lexed.tokens);
        match parsed.input {
            ReplInput::Item(item) => self.commit(typed, Some(item), None),
            ReplInput::Stmt(Stmt::Let {
                mutable, name, ty, ..
            }) => {
                self.commit(typed, None, Some((name, ty, mutable)));
            }
            ReplInput::Stmt(_) => self.commit(typed, None, None),
            ReplInput::Empty => {}
        }
    }

    fn check_item(&self, source: &str, item: Item) -> TypedInput {
        if let Item::Fn(f) = &item {
            if f.name == "main" {
                return TypedInput {
                    source: source.to_string(),
                    kind: InputKind::Item,
                    expr_ty: None,
                    diagnostics: vec![Diagnostic::error(
                        "E0501",
                        REPL_FILE,
                        f.span,
                        "the REPL already runs a session `main`",
                        "enter statements and expressions directly; define helpers with another name",
                    )],
                };
            }
        }
        let program = self.program_with_item(item, &[]);
        let checked = check_repl(REPL_FILE, &program);
        TypedInput {
            source: source.to_string(),
            kind: InputKind::Item,
            expr_ty: None,
            diagnostics: checked.diagnostics,
        }
    }

    fn check_stmt(&self, source: &str, stmt: Stmt) -> TypedInput {
        if let Some(diag) = reject_session_stmt(&stmt) {
            return TypedInput {
                source: source.to_string(),
                kind: InputKind::Stmt,
                expr_ty: None,
                diagnostics: vec![diag],
            };
        }
        let kind = if matches!(stmt, Stmt::Expr { .. }) {
            InputKind::Expr
        } else {
            InputKind::Stmt
        };
        let program = self.program_with_stmt(stmt);
        let checked = check_repl(REPL_FILE, &program);
        TypedInput {
            source: source.to_string(),
            kind,
            expr_ty: checked.expr_ty,
            diagnostics: checked.diagnostics,
        }
    }

    fn program_with_item(&self, item: Item, extra: &[Stmt]) -> Program {
        let mut items = self.items.clone();
        items.push(item);
        items.push(session_main(self.restore_stmts(extra)));
        Program { items }
    }

    fn program_with_stmt(&self, stmt: Stmt) -> Program {
        let mut items = self.items.clone();
        items.push(session_main(self.restore_stmts(&[stmt])));
        Program { items }
    }

    fn restore_stmts(&self, extra: &[Stmt]) -> Vec<Stmt> {
        let mut stmts = Vec::new();
        for b in &self.bindings {
            stmts.push(binding_stmt(b));
        }
        stmts.extend(extra.iter().cloned());
        stmts
    }

    /// Synthetic program that restores bindings and runs `extra` statements.
    pub fn eval_program(&self, extra: &[Stmt]) -> Program {
        let mut items = self.items.clone();
        items.push(session_main(self.restore_stmts(extra)));
        Program { items }
    }

    pub fn update_literals(&mut self, literals: &[(String, String)]) {
        for (name, lit) in literals {
            if let Some(b) = self.bindings.iter_mut().find(|b| b.name == *name) {
                b.literal = lit.clone();
            }
        }
    }

    fn binding_snapshot_names(&self, extra_let: Option<&str>) -> Vec<String> {
        let mut names: Vec<String> = self.bindings.iter().map(|b| b.name.clone()).collect();
        if let Some(name) = extra_let {
            if !names.iter().any(|n| n == name) {
                names.push(name.to_string());
            }
        }
        names
    }
}

/// Outcome of evaluating one REPL input.
#[derive(Debug, Clone)]
pub struct EvalResult {
    pub ok: bool,
    pub value: Option<String>,
    pub ty: Option<String>,
    pub stdout: String,
    pub stderr: String,
    pub diagnostics: Vec<Diagnostic>,
}

impl Session {
    /// Type-check and, when needed, compile and run `source` in this session.
    pub fn eval_input(&mut self, source: &str) -> EvalResult {
        let typed = self.check_input(source);
        if typed.kind == InputKind::Empty {
            return EvalResult {
                ok: true,
                value: None,
                ty: None,
                stdout: String::new(),
                stderr: String::new(),
                diagnostics: Vec::new(),
            };
        }
        if !typed.diagnostics.is_empty() {
            return EvalResult {
                ok: false,
                value: None,
                ty: typed.expr_ty.as_ref().map(type_label),
                stdout: String::new(),
                stderr: String::new(),
                diagnostics: typed.diagnostics,
            };
        }
        if typed.kind == InputKind::Item {
            self.accept(&typed);
            return EvalResult {
                ok: true,
                value: None,
                ty: None,
                stdout: String::new(),
                stderr: String::new(),
                diagnostics: Vec::new(),
            };
        }

        let lexed = lexer::lex(REPL_FILE, source);
        let parsed = parser::parse_repl(REPL_FILE, lexed.tokens);
        let ReplInput::Stmt(stmt) = parsed.input else {
            return EvalResult {
                ok: false,
                value: None,
                ty: None,
                stdout: String::new(),
                stderr: String::new(),
                diagnostics: parsed.diagnostics,
            };
        };

        let mut extra = Vec::new();
        let mut result_name = None;
        if typed.kind == InputKind::Expr {
            if let (Stmt::Expr { expr, span }, Some(ty)) = (&stmt, typed.expr_ty.clone()) {
                if ty != Ty::Void {
                    extra.push(Stmt::Let {
                        mutable: false,
                        name: "__repl_value".into(),
                        ty: ty_ast(&ty),
                        value: expr.clone(),
                        span: *span,
                    });
                    result_name = Some("__repl_value".to_string());
                } else {
                    extra.push(stmt.clone());
                }
            } else {
                extra.push(stmt.clone());
            }
        } else {
            extra.push(stmt.clone());
        }

        let new_let = match &stmt {
            Stmt::Let { name, .. } => Some(name.as_str()),
            _ => None,
        };
        let snap_names = self.binding_snapshot_names(new_let);
        match self.run_extra(&extra, &snap_names, result_name.as_deref()) {
            Ok(run) => {
                if !run.ok {
                    return EvalResult {
                        ok: false,
                        value: None,
                        ty: typed.expr_ty.as_ref().map(type_label),
                        stdout: run.stdout,
                        stderr: run.stderr,
                        diagnostics: Vec::new(),
                    };
                }
                self.accept(&typed);
                if let Ok(bytes) = std::fs::read(&run.snap_path) {
                    if let Ok(vals) = crate::snap::read_snapshot(&bytes) {
                        let mut lits = Vec::new();
                        for (name, val) in vals {
                            if name == "__repl_value" {
                                continue;
                            }
                            if let Some(b) = self.bindings.iter().find(|b| b.name == name) {
                                match crate::snap::literal_of(&val, &b.ty, &self.items) {
                                    Ok(lit) => lits.push((name, lit)),
                                    Err(msg) => {
                                        return EvalResult {
                                            ok: false,
                                            value: None,
                                            ty: None,
                                            stdout: run.stdout,
                                            stderr: run.stderr,
                                            diagnostics: vec![Diagnostic::error(
                                                "E0503",
                                                REPL_FILE,
                                                Span::dummy(),
                                                msg,
                                                "avoid binding task.Handle values across REPL inputs",
                                            )],
                                        };
                                    }
                                }
                            }
                        }
                        self.update_literals(&lits);
                    }
                }
                EvalResult {
                    ok: true,
                    value: run.value,
                    ty: typed.expr_ty.as_ref().map(type_label),
                    stdout: run.stdout,
                    stderr: run.stderr,
                    diagnostics: Vec::new(),
                }
            }
            Err(diagnostics) => EvalResult {
                ok: false,
                value: None,
                ty: typed.expr_ty.as_ref().map(type_label),
                stdout: String::new(),
                stderr: String::new(),
                diagnostics,
            },
        }
    }

    fn run_extra(
        &self,
        extra: &[Stmt],
        snap_names: &[String],
        result_name: Option<&str>,
    ) -> Result<RunBits, Vec<Diagnostic>> {
        let program = self.eval_program(extra);
        let source = crate::fmt::format_program(&program);
        let (diagnostics, checked) = crate::check::compile_check_with(REPL_FILE, &source, true);
        if !diagnostics.is_empty() {
            return Err(diagnostics);
        }
        let dir = session_dir();
        let _ = std::fs::create_dir_all(&dir);
        let snap_path = dir.join("snap.bin");
        let result_path = dir.join("result.txt");
        let _ = std::fs::remove_file(&snap_path);
        let _ = std::fs::remove_file(&result_path);
        let epilogue = snapshot_epilogue(&snap_path, &result_path, snap_names, result_name);
        let c_src = crate::codegen::emit_c_with_epilogue(&checked, Some(&epilogue));
        let compiled =
            crate::driver::compile_c(std::path::Path::new(REPL_FILE), &source, &c_src, &epilogue)?;
        let output = crate::driver::run_binary_capture(&compiled.binary, &[]);
        if output.code != 0 {
            return Ok(RunBits {
                ok: false,
                value: None,
                stdout: output.stdout,
                stderr: output.stderr,
                snap_path,
            });
        }
        let value = if result_name.is_some() {
            std::fs::read_to_string(&result_path).ok()
        } else {
            None
        };
        Ok(RunBits {
            ok: true,
            value,
            stdout: output.stdout,
            stderr: output.stderr,
            snap_path,
        })
    }
}

struct RunBits {
    ok: bool,
    value: Option<String>,
    stdout: String,
    stderr: String,
    snap_path: std::path::PathBuf,
}

fn session_dir() -> std::path::PathBuf {
    std::env::temp_dir().join(format!("rodeo-saddle-{}", std::process::id()))
}

fn snapshot_epilogue(
    snap_path: &std::path::Path,
    result_path: &std::path::Path,
    names: &[String],
    result_name: Option<&str>,
) -> String {
    let mut out = String::new();
    if names.is_empty() {
        out.push_str(&format!(
            "    rd_repl_write_snapshot(\"{}\", 0, NULL, NULL);\n",
            escape_c_path(snap_path)
        ));
    } else {
        let c_names = names
            .iter()
            .map(|n| format!("\"{n}\""))
            .collect::<Vec<_>>()
            .join(", ");
        let c_vals = names.join(", ");
        out.push_str(&format!(
            "    {{\n        const char *__repl_names[] = {{{c_names}}};\n        RdVal __repl_vals[] = {{{c_vals}}};\n        rd_repl_write_snapshot(\"{}\", {}, __repl_names, __repl_vals);\n    }}\n",
            escape_c_path(snap_path),
            names.len()
        ));
    }
    if let Some(name) = result_name {
        out.push_str(&format!(
            "    rd_repl_write_display(\"{}\", {name});\n",
            escape_c_path(result_path)
        ));
    }
    out
}

fn escape_c_path(path: &std::path::Path) -> String {
    path.display()
        .to_string()
        .replace('\\', "\\\\")
        .replace('"', "\\\"")
}

fn ty_ast(ty: &Ty) -> Type {
    let kind = match ty {
        Ty::I64 => TypeKind::Named {
            name: "i64".into(),
            args: Vec::new(),
        },
        Ty::F64 => TypeKind::Named {
            name: "f64".into(),
            args: Vec::new(),
        },
        Ty::Bool => TypeKind::Named {
            name: "bool".into(),
            args: Vec::new(),
        },
        Ty::Str => TypeKind::Named {
            name: "str".into(),
            args: Vec::new(),
        },
        Ty::Void => TypeKind::Named {
            name: "void".into(),
            args: Vec::new(),
        },
        Ty::Duration => TypeKind::Named {
            name: "Duration".into(),
            args: Vec::new(),
        },
        Ty::Error => TypeKind::Named {
            name: "Error".into(),
            args: Vec::new(),
        },
        Ty::List(inner) => TypeKind::List(Box::new(ty_ast(inner))),
        Ty::Map(k, v) => TypeKind::Map {
            key: Box::new(ty_ast(k)),
            value: Box::new(ty_ast(v)),
        },
        Ty::Result(inner) => TypeKind::Result(Box::new(ty_ast(inner))),
        Ty::Struct(n) | Ty::Enum(n) => TypeKind::Named {
            name: n.clone(),
            args: Vec::new(),
        },
        Ty::Handle(inner) => TypeKind::Named {
            name: "task.Handle".into(),
            args: vec![ty_ast(inner)],
        },
        Ty::Fn { .. } | Ty::Unknown => TypeKind::Named {
            name: "i64".into(),
            args: Vec::new(),
        },
    };
    Type {
        kind,
        span: Span::dummy(),
    }
}

const HELP: &str = "\
REPL commands:
  :help           show this help
  :type <expr>    print the type of an expression
  :defs           list session definitions and bindings
  :reset          clear the session
  :load <file>    load definitions and run `main` from a .rodeo file
  :save <file>    write the session as a runnable .rodeo program
  :quit           exit
";

/// Agent mode: one input per line, one JSON result per line.
pub fn run_json() -> i32 {
    use std::io::{BufRead, Write};
    let stdin = std::io::stdin();
    let mut stdout = std::io::stdout();
    let mut session = Session::new();
    for line in stdin.lock().lines() {
        let Ok(line) = line else {
            break;
        };
        if line.trim().is_empty() {
            continue;
        }
        let input = match parse_json_line(&line) {
            Ok(s) => s,
            Err(msg) => {
                let _ = writeln!(
                    stdout,
                    "{{\"ok\":false,\"value\":null,\"type\":null,\"stdout\":\"\",\"diagnostics\":[{{\"code\":\"E0504\",\"severity\":\"error\",\"message\":{},\"fix\":\"send one Rodeo input per line, or a JSON object with an input field\"}}]}}",
                    json_string(&msg)
                );
                let _ = stdout.flush();
                continue;
            }
        };
        if input.trim() == ":quit" {
            break;
        }
        let result = eval_or_command(&mut session, &input);
        let _ = writeln!(stdout, "{}", result_json(&result));
        let _ = stdout.flush();
        if result.quit {
            break;
        }
    }
    0
}

struct JsonEval {
    ok: bool,
    value: Option<String>,
    ty: Option<String>,
    stdout: String,
    diagnostics: Vec<Diagnostic>,
    quit: bool,
}

fn eval_or_command(session: &mut Session, input: &str) -> JsonEval {
    let trimmed = input.trim();
    if let Some(cmd) = trimmed.strip_prefix(':') {
        return command_json(session, cmd);
    }
    let result = session.eval_input(input);
    JsonEval {
        ok: result.ok,
        value: result.value,
        ty: result.ty,
        stdout: result.stdout,
        diagnostics: result.diagnostics,
        quit: false,
    }
}

fn command_json(session: &mut Session, cmd: &str) -> JsonEval {
    let mut parts = cmd.splitn(2, char::is_whitespace);
    let name = parts.next().unwrap_or("");
    let arg = parts.next().unwrap_or("").trim();
    match name {
        "quit" | "exit" => JsonEval {
            ok: true,
            value: None,
            ty: None,
            stdout: String::new(),
            diagnostics: Vec::new(),
            quit: true,
        },
        "help" => JsonEval {
            ok: true,
            value: Some(HELP.trim().to_string()),
            ty: Some("str".into()),
            stdout: String::new(),
            diagnostics: Vec::new(),
            quit: false,
        },
        "reset" => {
            session.reset();
            JsonEval {
                ok: true,
                value: None,
                ty: None,
                stdout: String::new(),
                diagnostics: Vec::new(),
                quit: false,
            }
        }
        "defs" => {
            let mut lines = Vec::new();
            for src in session.item_sources() {
                lines.push(src.lines().next().unwrap_or(src).to_string());
            }
            for (n, ty, mutable) in session.binding_names() {
                let kw = if mutable { "var" } else { "let" };
                lines.push(format!("{kw} {n}: {ty}"));
            }
            JsonEval {
                ok: true,
                value: Some(lines.join("\n")),
                ty: Some("str".into()),
                stdout: String::new(),
                diagnostics: Vec::new(),
                quit: false,
            }
        }
        "type" => {
            let typed = session.check_input(arg);
            JsonEval {
                ok: typed.diagnostics.is_empty() && typed.expr_ty.is_some(),
                value: typed.expr_ty.as_ref().map(type_label),
                ty: typed.expr_ty.as_ref().map(|_| "str".into()),
                stdout: String::new(),
                diagnostics: typed.diagnostics,
                quit: false,
            }
        }
        "save" => match std::fs::write(arg, session.save_source()) {
            Ok(()) => JsonEval {
                ok: true,
                value: Some(arg.to_string()),
                ty: Some("str".into()),
                stdout: String::new(),
                diagnostics: Vec::new(),
                quit: false,
            },
            Err(err) => JsonEval {
                ok: false,
                value: None,
                ty: None,
                stdout: String::new(),
                diagnostics: vec![Diagnostic::error(
                    "E0505",
                    REPL_FILE,
                    Span::dummy(),
                    format!("cannot write `{arg}`: {err}"),
                    "pass a writable path",
                )],
                quit: false,
            },
        },
        "load" => match session.load_file(arg) {
            Ok(result) => JsonEval {
                ok: result.ok,
                value: result.value,
                ty: result.ty,
                stdout: result.stdout,
                diagnostics: result.diagnostics,
                quit: false,
            },
            Err(diagnostics) => JsonEval {
                ok: false,
                value: None,
                ty: None,
                stdout: String::new(),
                diagnostics,
                quit: false,
            },
        },
        other => JsonEval {
            ok: false,
            value: None,
            ty: None,
            stdout: String::new(),
            diagnostics: vec![Diagnostic::error(
                "E0506",
                REPL_FILE,
                Span::dummy(),
                format!("unknown command `:{other}`"),
                "type `:help`",
            )],
            quit: false,
        },
    }
}

fn result_json(result: &JsonEval) -> String {
    let mut out = String::from("{\"ok\":");
    out.push_str(if result.ok { "true" } else { "false" });
    out.push_str(",\"value\":");
    match &result.value {
        Some(v) => out.push_str(&json_string(v)),
        None => out.push_str("null"),
    }
    out.push_str(",\"type\":");
    match &result.ty {
        Some(v) => out.push_str(&json_string(v)),
        None => out.push_str("null"),
    }
    out.push_str(",\"stdout\":");
    out.push_str(&json_string(&result.stdout));
    out.push_str(",\"diagnostics\":[");
    for (i, d) in crate::diag::dedupe(&result.diagnostics).iter().enumerate() {
        if i > 0 {
            out.push(',');
        }
        out.push_str("{\"code\":");
        out.push_str(&json_string(d.code));
        out.push_str(",\"severity\":");
        out.push_str(&json_string(d.severity.as_str()));
        out.push_str(",\"message\":");
        out.push_str(&json_string(&d.message));
        out.push_str(",\"fix\":");
        out.push_str(&json_string(&d.fix));
        out.push('}');
    }
    out.push_str("]}");
    out
}

fn parse_json_line(line: &str) -> Result<String, String> {
    let trimmed = line.trim();
    if !trimmed.starts_with('{') {
        return Ok(line.to_string());
    }
    extract_json_input(trimmed).ok_or_else(|| "JSON input needs an `input` string field".into())
}

fn extract_json_input(s: &str) -> Option<String> {
    let key = "\"input\"";
    let idx = s.find(key)?;
    let rest = s[idx + key.len()..].trim_start();
    let rest = rest.strip_prefix(':')?.trim_start();
    parse_json_string(rest)
}

fn parse_json_string(s: &str) -> Option<String> {
    let mut chars = s.chars();
    if chars.next()? != '"' {
        return None;
    }
    let mut out = String::new();
    while let Some(c) = chars.next() {
        match c {
            '"' => return Some(out),
            '\\' => match chars.next()? {
                '"' => out.push('"'),
                '\\' => out.push('\\'),
                '/' => out.push('/'),
                'n' => out.push('\n'),
                't' => out.push('\t'),
                'r' => out.push('\r'),
                other => out.push(other),
            },
            c => out.push(c),
        }
    }
    None
}

fn json_string(s: &str) -> String {
    let mut out = String::from("\"");
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if c.is_control() => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

/// Run the REPL on stdin/stdout. Used by `rodeo saddle`.
pub fn run_stdio() -> i32 {
    use std::io::IsTerminal;
    if std::io::stdin().is_terminal() && std::io::stdout().is_terminal() && run_tty().is_ok() {
        return 0;
    }
    run_lines(false)
}

fn run_tty() -> Result<(), ()> {
    use std::io::Write;
    let mut editor = rustyline::DefaultEditor::new().map_err(|_| ())?;
    let mut stdout = std::io::stdout();
    let mut session = Session::new();
    let mut pending = String::new();
    loop {
        let prompt = if pending.is_empty() {
            "saddle> "
        } else {
            "...... "
        };
        match editor.readline(prompt) {
            Ok(line) => {
                let _ = editor.add_history_entry(line.as_str());
                if !pending.is_empty() {
                    pending.push('\n');
                }
                pending.push_str(&line);
                if parser::repl_needs_more(&pending) {
                    continue;
                }
                let input = std::mem::take(&mut pending);
                if !handle_input(&mut session, &input, &mut stdout) {
                    break;
                }
                let _ = stdout.flush();
            }
            Err(rustyline::error::ReadlineError::Interrupted) => {
                pending.clear();
            }
            Err(rustyline::error::ReadlineError::Eof) => break,
            Err(_) => return Err(()),
        }
    }
    Ok(())
}

fn run_lines(prompts: bool) -> i32 {
    use std::io::{BufRead, Write};
    let stdin = std::io::stdin();
    let mut stdout = std::io::stdout();
    let mut session = Session::new();
    let mut pending = String::new();
    if prompts {
        let _ = write!(stdout, "saddle> ");
        let _ = stdout.flush();
    }
    for line in stdin.lock().lines() {
        let Ok(line) = line else {
            break;
        };
        if !pending.is_empty() {
            pending.push('\n');
        }
        pending.push_str(&line);
        if parser::repl_needs_more(&pending) {
            if prompts {
                let _ = write!(stdout, "...... ");
                let _ = stdout.flush();
            }
            continue;
        }
        let input = std::mem::take(&mut pending);
        if !handle_input(&mut session, &input, &mut stdout) {
            break;
        }
        if prompts {
            let _ = write!(stdout, "saddle> ");
        }
        let _ = stdout.flush();
    }
    0
}

fn handle_input(session: &mut Session, input: &str, stdout: &mut impl std::io::Write) -> bool {
    let trimmed = input.trim();
    if trimmed.is_empty() {
        return true;
    }
    if let Some(cmd) = trimmed.strip_prefix(':') {
        return handle_command(session, cmd, stdout);
    }
    let result = session.eval_input(input);
    write_eval(stdout, &result);
    true
}

fn handle_command(session: &mut Session, cmd: &str, stdout: &mut impl std::io::Write) -> bool {
    let mut parts = cmd.splitn(2, char::is_whitespace);
    let name = parts.next().unwrap_or("");
    let arg = parts.next().unwrap_or("").trim();
    match name {
        "quit" | "exit" => false,
        "help" => {
            let _ = write!(stdout, "{HELP}");
            true
        }
        "reset" => {
            session.reset();
            true
        }
        "defs" => {
            for src in session.item_sources() {
                let first = src.lines().next().unwrap_or(src);
                let _ = writeln!(stdout, "{first}");
            }
            for (name, ty, mutable) in session.binding_names() {
                let kw = if mutable { "var" } else { "let" };
                let _ = writeln!(stdout, "{kw} {name}: {ty}");
            }
            true
        }
        "type" => {
            if arg.is_empty() {
                eprintln!("error: `:type` needs an expression\nfix: :type 1 + 2");
                return true;
            }
            let typed = session.check_input(arg);
            if !typed.diagnostics.is_empty() {
                eprint!("{}", crate::diag::render_human(&typed.diagnostics));
            } else if let Some(ty) = typed.expr_ty {
                let _ = writeln!(stdout, "{}", type_label(&ty));
            } else {
                eprintln!("error: `:type` needs an expression\nfix: :type n + 1");
            }
            true
        }
        "save" => {
            if arg.is_empty() {
                eprintln!("error: `:save` needs a path\nfix: :save session.rodeo");
                return true;
            }
            match std::fs::write(arg, session.save_source()) {
                Ok(()) => true,
                Err(err) => {
                    eprintln!("error: cannot write `{arg}`: {err}\nfix: pass a writable path");
                    true
                }
            }
        }
        "load" => {
            if arg.is_empty() {
                eprintln!("error: `:load` needs a path\nfix: :load script.rodeo");
                return true;
            }
            match session.load_file(arg) {
                Ok(result) => {
                    write_eval(stdout, &result);
                    true
                }
                Err(diagnostics) => {
                    eprint!("{}", crate::diag::render_human(&diagnostics));
                    true
                }
            }
        }
        other => {
            eprintln!("error: unknown command `:{other}`\nfix: type `:help`");
            true
        }
    }
}

fn write_eval(stdout: &mut impl std::io::Write, result: &EvalResult) {
    if !result.stdout.is_empty() {
        let _ = write!(stdout, "{}", result.stdout);
    }
    if !result.diagnostics.is_empty() {
        eprint!("{}", crate::diag::render_human(&result.diagnostics));
    } else if !result.stderr.is_empty() {
        eprint!("{}", result.stderr);
    }
    if let (Some(value), Some(ty)) = (&result.value, &result.ty) {
        let _ = writeln!(stdout, "=> {value} : {ty}");
    }
}

impl Session {
    pub fn save_source(&self) -> String {
        let mut out = String::new();
        for src in &self.item_sources {
            out.push_str(src.trim());
            out.push_str("\n\n");
        }
        out.push_str("fn main() -> !void {\n");
        for src in &self.body_sources {
            for line in src.lines() {
                out.push_str("    ");
                out.push_str(line);
                out.push('\n');
            }
        }
        out.push_str("}\n");
        out
    }

    pub fn load_file(&mut self, path: &str) -> Result<EvalResult, Vec<Diagnostic>> {
        let source = crate::driver::read_source(std::path::Path::new(path))?;
        let (diagnostics, program) = crate::check::compile_check(path, &source);
        if !diagnostics.is_empty() {
            return Err(diagnostics);
        }
        let mut last = EvalResult {
            ok: true,
            value: None,
            ty: None,
            stdout: String::new(),
            stderr: String::new(),
            diagnostics: Vec::new(),
        };
        for item in program.items {
            match item {
                Item::Fn(f) if f.name == "main" => {
                    for stmt in f.body.stmts {
                        let src = stmt_source(&stmt);
                        last = self.eval_input(&src);
                        if !last.ok {
                            return Ok(last);
                        }
                    }
                }
                other => {
                    let src = item_source(&other);
                    last = self.eval_input(&src);
                    if !last.ok {
                        return Ok(last);
                    }
                }
            }
        }
        Ok(last)
    }
}

fn item_source(item: &Item) -> String {
    crate::fmt::format_program(&Program {
        items: vec![item.clone()],
    })
}

fn stmt_source(stmt: &Stmt) -> String {
    let program = Program {
        items: vec![session_main(vec![stmt.clone()])],
    };
    let formatted = crate::fmt::format_program(&program);
    formatted
        .lines()
        .skip(1)
        .take_while(|l| *l != "}")
        .map(|l| l.strip_prefix("    ").unwrap_or(l))
        .collect::<Vec<_>>()
        .join("\n")
}

fn session_main(stmts: Vec<Stmt>) -> Item {
    Item::Fn(FnDecl {
        name: "main".into(),
        params: Vec::new(),
        ret: Type {
            kind: TypeKind::Result(Box::new(Type {
                kind: TypeKind::Named {
                    name: "void".into(),
                    args: Vec::new(),
                },
                span: Span::dummy(),
            })),
            span: Span::dummy(),
        },
        body: Block {
            stmts,
            span: Span::dummy(),
        },
        span: Span::dummy(),
    })
}

fn binding_stmt(b: &Binding) -> Stmt {
    Stmt::Let {
        mutable: b.mutable,
        name: b.name.clone(),
        ty: b.ty_ast.clone(),
        value: parse_literal_expr(&b.literal),
        span: Span::dummy(),
    }
}

fn parse_literal_expr(literal: &str) -> Expr {
    let lexed = lexer::lex(REPL_FILE, literal);
    let parsed = parser::parse_repl(REPL_FILE, lexed.tokens);
    if let ReplInput::Stmt(Stmt::Expr { expr, .. }) = parsed.input {
        return expr;
    }
    Expr {
        kind: ExprKind::Int(0),
        span: Span::dummy(),
    }
}

fn resolve_ty(ty: &Type, items: &[Item]) -> Ty {
    match &ty.kind {
        TypeKind::List(inner) => Ty::List(Box::new(resolve_ty(inner, items))),
        TypeKind::Map { key, value } => Ty::Map(
            Box::new(resolve_ty(key, items)),
            Box::new(resolve_ty(value, items)),
        ),
        TypeKind::Result(inner) => Ty::Result(Box::new(resolve_ty(inner, items))),
        TypeKind::Named { name, args } => match name.as_str() {
            "i64" => Ty::I64,
            "f64" => Ty::F64,
            "bool" => Ty::Bool,
            "str" => Ty::Str,
            "void" => Ty::Void,
            "Duration" => Ty::Duration,
            "Error" => Ty::Error,
            "task.Handle" => Ty::Handle(Box::new(
                args.first()
                    .map(|a| resolve_ty(a, items))
                    .unwrap_or(Ty::Unknown),
            )),
            other => {
                if items
                    .iter()
                    .any(|i| matches!(i, Item::Struct(s) if s.name == other))
                    || matches!(other, "fs.Entry" | "proc.Output" | "http.Response")
                {
                    Ty::Struct(other.to_string())
                } else if items
                    .iter()
                    .any(|i| matches!(i, Item::Enum(e) if e.name == other))
                {
                    Ty::Enum(other.to_string())
                } else {
                    Ty::Unknown
                }
            }
        },
    }
}

fn placeholder_literal(ty: &Ty, items: &[Item]) -> String {
    match ty {
        Ty::I64 => "0".into(),
        Ty::F64 => "0.0".into(),
        Ty::Bool => "false".into(),
        Ty::Str => "\"\"".into(),
        Ty::Duration => "0ms".into(),
        Ty::Error => "Error { msg: \"\", code: \"error\" }".into(),
        Ty::Void | Ty::Unknown => "0".into(),
        Ty::List(_) => "[]".into(),
        Ty::Map(_, _) => "{}".into(),
        Ty::Result(inner) => format!("Ok(value: {})", placeholder_literal(inner, items)),
        Ty::Handle(_) => "0".into(),
        Ty::Fn { .. } => "0".into(),
        Ty::Struct(name) => struct_placeholder(name, items),
        Ty::Enum(name) => enum_placeholder(name, items),
    }
}

fn struct_placeholder(name: &str, items: &[Item]) -> String {
    let fields = struct_fields(name, items);
    let inner = fields
        .iter()
        .map(|(n, t)| format!("{n}: {}", placeholder_literal(t, items)))
        .collect::<Vec<_>>()
        .join(", ");
    format!("{name} {{ {inner} }}")
}

fn struct_fields(name: &str, items: &[Item]) -> Vec<(String, Ty)> {
    for item in items {
        if let Item::Struct(s) = item {
            if s.name == name {
                return s
                    .fields
                    .iter()
                    .map(|f| (f.name.clone(), resolve_ty(&f.ty, items)))
                    .collect();
            }
        }
    }
    match name {
        "Error" => vec![("msg".into(), Ty::Str), ("code".into(), Ty::Str)],
        "fs.Entry" => vec![
            ("path".into(), Ty::Str),
            ("is_file".into(), Ty::Bool),
            ("is_dir".into(), Ty::Bool),
            ("size".into(), Ty::I64),
        ],
        "proc.Output" => vec![
            ("stdout".into(), Ty::Str),
            ("stderr".into(), Ty::Str),
            ("status".into(), Ty::I64),
        ],
        "http.Response" => vec![
            ("status".into(), Ty::I64),
            ("body".into(), Ty::Str),
            ("ok".into(), Ty::Bool),
        ],
        _ => Vec::new(),
    }
}

fn enum_placeholder(name: &str, items: &[Item]) -> String {
    for item in items {
        if let Item::Enum(e) = item {
            if e.name == name {
                if let Some(v) = e.variants.first() {
                    if v.payload.is_empty() {
                        return v.name.clone();
                    }
                    let inner = v
                        .payload
                        .iter()
                        .map(|f| {
                            format!(
                                "{}: {}",
                                f.name,
                                placeholder_literal(&resolve_ty(&f.ty, items), items)
                            )
                        })
                        .collect::<Vec<_>>()
                        .join(", ");
                    return format!("{}({inner})", v.name);
                }
            }
        }
    }
    "0".into()
}

fn reject_session_stmt(stmt: &Stmt) -> Option<Diagnostic> {
    let (span, what) = match stmt {
        Stmt::Return { span, .. } => (*span, "`return`"),
        Stmt::Break { span } => (*span, "`break`"),
        Stmt::Continue { span } => (*span, "`continue`"),
        _ => return None,
    };
    Some(Diagnostic::error(
        "E0502",
        REPL_FILE,
        span,
        format!("{what} is not valid at the REPL top level"),
        "use `return`, `break`, and `continue` inside a function or loop",
    ))
}

/// Format a type the way Rodeo source writes it.
pub fn type_label(ty: &Ty) -> String {
    ty.to_string()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn check_ok(session: &Session, src: &str) -> TypedInput {
        let typed = session.check_input(src);
        assert!(
            typed.diagnostics.is_empty(),
            "unexpected diagnostics for {src:?}: {:?}",
            typed.diagnostics
        );
        typed
    }

    #[test]
    fn definition_then_use() {
        let mut session = Session::new();
        let def = check_ok(
            &session,
            "fn add(a: i64, b: i64) -> i64 {\n    return a + b\n}",
        );
        session.accept(&def);
        let bind = check_ok(&session, "let n: i64 = add(20, 22)");
        session.accept(&bind);
        let expr = check_ok(&session, "n");
        assert_eq!(expr.kind, InputKind::Expr);
        assert_eq!(expr.expr_ty, Some(Ty::I64));
    }

    #[test]
    fn error_does_not_commit() {
        let mut session = Session::new();
        let bad = session.check_input("let n: i64 = true");
        assert!(!bad.diagnostics.is_empty());
        session.accept(&bad);
        let expr = session.check_input("n");
        assert!(expr
            .diagnostics
            .iter()
            .any(|d| d.code == "E0224" || d.message.contains("unknown name")));
    }

    #[test]
    fn unused_result_is_printable() {
        let session = Session::new();
        let typed = check_ok(&session, "i64.parse(\"3\")");
        assert_eq!(typed.expr_ty, Some(Ty::Result(Box::new(Ty::I64))));
    }

    #[test]
    fn rejects_main_and_return() {
        let session = Session::new();
        let main = session.check_input("fn main() -> void {\n    print(\"x\")\n}");
        assert!(main.diagnostics.iter().any(|d| d.code == "E0501"));
        let ret = session.check_input("return");
        assert!(ret.diagnostics.iter().any(|d| d.code == "E0502"));
    }
}
