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
