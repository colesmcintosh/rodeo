use crate::ast::*;
use crate::diag::Diagnostic;
use crate::span::Span;
use crate::stdlib::{builtin_functions, builtin_structs, method_sig, suggest_stdlib};
use crate::types::Ty;
use std::collections::{HashMap, HashSet};

pub struct CheckOutput {
    pub diagnostics: Vec<Diagnostic>,
}

type EnumVariants = Vec<(String, Vec<(String, Ty)>)>;

pub fn check(file: &str, program: &Program) -> CheckOutput {
    check_with(file, program, false)
}

/// Type-check a program. When `repl` is true, a top-level `!T` expression in
/// `main` may be left unused so the REPL can print the result.
pub fn check_with(file: &str, program: &Program, repl: bool) -> CheckOutput {
    let mut cx = Checker {
        file: file.to_string(),
        diagnostics: Vec::new(),
        structs: HashMap::new(),
        enums: HashMap::new(),
        fns: HashMap::new(),
        scopes: vec![HashMap::new()],
        current_ret: Ty::Void,
        in_loop: 0,
        repl,
        repl_main: false,
        last_expr_ty: None,
    };
    cx.collect(program);
    cx.check_program(program);
    CheckOutput {
        diagnostics: cx.diagnostics,
    }
}

pub struct ReplCheckOutput {
    pub diagnostics: Vec<Diagnostic>,
    pub expr_ty: Option<Ty>,
}

/// Type-check a synthetic REPL program and return the type of the last
/// top-level expression in `main`, if any.
pub fn check_repl(file: &str, program: &Program) -> ReplCheckOutput {
    let mut cx = Checker {
        file: file.to_string(),
        diagnostics: Vec::new(),
        structs: HashMap::new(),
        enums: HashMap::new(),
        fns: HashMap::new(),
        scopes: vec![HashMap::new()],
        current_ret: Ty::Void,
        in_loop: 0,
        repl: true,
        repl_main: false,
        last_expr_ty: None,
    };
    cx.collect(program);
    cx.check_program(program);
    ReplCheckOutput {
        diagnostics: cx.diagnostics,
        expr_ty: cx.last_expr_ty,
    }
}

struct Binding {
    ty: Ty,
    mutable: bool,
}

struct Checker {
    file: String,
    diagnostics: Vec<Diagnostic>,
    structs: HashMap<String, Vec<(String, Ty)>>,
    enums: HashMap<String, EnumVariants>,
    fns: HashMap<String, (Vec<Ty>, Ty)>,
    scopes: Vec<HashMap<String, Binding>>,
    current_ret: Ty,
    in_loop: i32,
    repl: bool,
    repl_main: bool,
    last_expr_ty: Option<Ty>,
}

/// Pending postfix/infix nodes while walking a left spine on the heap.
/// Flat operator and field chains are unbounded in the parser.
enum ExprFrame<'a> {
    Unary {
        op: UnaryOp,
        span: Span,
    },
    Try {
        span: Span,
    },
    Binary {
        op: BinaryOp,
        right: &'a Expr,
        span: Span,
    },
    Field {
        name: &'a str,
        span: Span,
    },
    Index {
        index: &'a Expr,
        span: Span,
    },
}

impl Checker {
    fn collect(&mut self, program: &Program) {
        for (name, fields) in builtin_structs() {
            self.structs.insert(
                name.to_string(),
                fields
                    .into_iter()
                    .map(|(n, t)| (n.to_string(), t))
                    .collect(),
            );
        }
        for sig in builtin_functions() {
            self.fns.insert(sig.name.to_string(), (sig.params, sig.ret));
        }
        self.fns.insert(
            "json.parse".into(),
            (vec![Ty::Str], Ty::Result(Box::new(Ty::Unknown))),
        );
        self.fns
            .insert("json.stringify".into(), (vec![Ty::Unknown], Ty::Str));
        self.fns.insert(
            "task.spawn".into(),
            (
                vec![Ty::Unknown, Ty::Unknown],
                Ty::Handle(Box::new(Ty::Unknown)),
            ),
        );
        self.fns
            .insert("task.join".into(), (vec![Ty::Unknown], Ty::Unknown));
        self.fns.insert(
            "task.map".into(),
            (vec![Ty::Unknown, Ty::Unknown], Ty::Unknown),
        );
        self.fns.insert(
            "Ok".into(),
            (vec![Ty::Unknown], Ty::Result(Box::new(Ty::Unknown))),
        );
        self.fns.insert(
            "Err".into(),
            (vec![Ty::Error], Ty::Result(Box::new(Ty::Unknown))),
        );

        for item in &program.items {
            match item {
                Item::Struct(s) => {
                    if self.structs.contains_key(&s.name) {
                        self.error(
                            s.span,
                            "E0201",
                            format!("duplicate type `{}`", s.name),
                            "rename this struct",
                        );
                    }
                    let mut fields = Vec::new();
                    let mut seen = HashSet::new();
                    for f in &s.fields {
                        if !seen.insert(f.name.clone()) {
                            self.error(
                                f.span,
                                "E0202",
                                format!("duplicate field `{}`", f.name),
                                "remove the duplicate field",
                            );
                        }
                        fields.push((f.name.clone(), self.resolve_type(&f.ty)));
                    }
                    self.structs.insert(s.name.clone(), fields);
                }
                Item::Enum(e) => {
                    if self.enums.contains_key(&e.name) {
                        self.error(
                            e.span,
                            "E0201",
                            format!("duplicate type `{}`", e.name),
                            "rename this enum",
                        );
                    }
                    let mut variants = Vec::new();
                    for v in &e.variants {
                        if v.name == "Ok" || v.name == "Err" {
                            self.error(
                                v.span,
                                "E0203",
                                format!("`{}` is reserved for `!T` matching", v.name),
                                "rename this variant; match `!T` with `Ok` and `Err`",
                            );
                        }
                        let payload = v
                            .payload
                            .iter()
                            .map(|p| (p.name.clone(), self.resolve_type(&p.ty)))
                            .collect();
                        variants.push((v.name.clone(), payload));
                    }
                    self.enums.insert(e.name.clone(), variants);
                }
                Item::Fn(f) => {
                    if self.fns.contains_key(&f.name) {
                        self.error(
                            f.span,
                            "E0204",
                            format!("duplicate function `{}`", f.name),
                            "rename this function",
                        );
                    }
                    let params = f.params.iter().map(|p| self.resolve_type(&p.ty)).collect();
                    let ret = self.resolve_type(&f.ret);
                    self.fns.insert(f.name.clone(), (params, ret));
                }
            }
        }
    }

    fn check_program(&mut self, program: &Program) {
        let mut has_main = false;
        for item in &program.items {
            if let Item::Fn(f) = item {
                if f.name == "main" {
                    has_main = true;
                    if !f.params.is_empty() {
                        self.error(
                            f.span,
                            "E0205",
                            "`main` takes no parameters",
                            "use `env.args()` to read command-line arguments",
                        );
                    }
                    let ret = self.resolve_type(&f.ret);
                    if ret != Ty::Void && ret != Ty::Result(Box::new(Ty::Void)) {
                        self.error(
                            f.span,
                            "E0206",
                            "`main` must return `void` or `!void`",
                            "change the return type to `!void`",
                        );
                    }
                }
                self.check_fn(f);
            }
        }
        if !has_main {
            self.error(
                Span::dummy(),
                "E0207",
                "missing `main`",
                "add `fn main() -> !void { ... }`",
            );
        }
    }

    fn check_fn(&mut self, f: &FnDecl) {
        self.scopes = vec![HashMap::new()];
        self.repl_main = self.repl && f.name == "main";
        self.current_ret = self.resolve_type(&f.ret);
        for p in &f.params {
            let ty = self.resolve_type(&p.ty);
            self.declare(&p.name, ty, false, p.span);
        }
        self.check_block(&f.body, false);
        let implicit_ok =
            self.current_ret == Ty::Void || self.current_ret == Ty::Result(Box::new(Ty::Void));
        if !implicit_ok && !block_returns(&f.body) {
            self.error(
                f.body.span,
                "E0208",
                format!("function `{}` must return {}", f.name, self.current_ret),
                format!("add `return ...` with a value of type {}", self.current_ret),
            );
        }
    }

    fn check_block(&mut self, block: &Block, new_scope: bool) {
        if new_scope {
            self.scopes.push(HashMap::new());
        }
        for stmt in &block.stmts {
            self.check_stmt(stmt);
        }
        if new_scope {
            self.scopes.pop();
        }
    }

    fn check_stmt(&mut self, stmt: &Stmt) {
        match stmt {
            Stmt::Let {
                mutable,
                name,
                ty,
                value,
                span,
            } => {
                let expected = self.resolve_type(ty);
                let actual = self.check_expr(value, Some(&expected));
                self.expect_ty(*span, &expected, &actual, "binding");
                self.declare(name, expected, *mutable, *span);
            }
            Stmt::Assign {
                target,
                value,
                span,
            } => {
                let tty = self.check_lvalue(target);
                let vty = self.check_expr(value, Some(&tty));
                self.expect_ty(*span, &tty, &vty, "assignment");
            }
            Stmt::Return { value, span } => {
                let expected = self.current_ret.clone();
                match (value, &expected) {
                    (None, Ty::Void) => {}
                    (None, Ty::Result(inner)) if **inner == Ty::Void => {}
                    (None, other) => self.error(
                        *span,
                        "E0209",
                        format!("expected a return value of type {other}"),
                        format!("write `return ...` with a {other} value"),
                    ),
                    (Some(expr), Ty::Void) => {
                        let actual = self.check_expr(expr, None);
                        self.error(
                            *span,
                            "E0210",
                            format!("void function cannot return {actual}"),
                            "remove the return value, or change the function return type",
                        );
                    }
                    (Some(expr), expected) => {
                        let actual = self.check_expr(expr, Some(expected));
                        if let (Ty::Result(inner), other) = (expected, &actual) {
                            if other == inner.as_ref() {
                                return;
                            }
                        }
                        self.expect_ty(*span, expected, &actual, "return");
                    }
                }
            }
            Stmt::Break { span } | Stmt::Continue { span } => {
                if self.in_loop == 0 {
                    self.error(
                        *span,
                        "E0211",
                        "`break`/`continue` used outside a loop",
                        "move this inside `for` or `while`",
                    );
                }
            }
            Stmt::If { .. } => {
                let mut current = stmt;
                loop {
                    let Stmt::If {
                        cond,
                        then_block,
                        else_branch,
                        span,
                    } = current
                    else {
                        self.check_stmt(current);
                        break;
                    };
                    let cty = self.check_expr(cond, Some(&Ty::Bool));
                    self.expect_ty(*span, &Ty::Bool, &cty, "if condition");
                    self.check_block(then_block, true);
                    match else_branch {
                        Some(ElseBranch::Else(b)) => {
                            self.check_block(b, true);
                            break;
                        }
                        Some(ElseBranch::ElseIf(s)) => current = s,
                        None => break,
                    }
                }
            }
            Stmt::While { cond, body, span } => {
                let cty = self.check_expr(cond, Some(&Ty::Bool));
                self.expect_ty(*span, &Ty::Bool, &cty, "while condition");
                self.in_loop += 1;
                self.check_block(body, true);
                self.in_loop -= 1;
            }
            Stmt::For {
                name,
                ty,
                iter,
                filter,
                body,
                span,
            } => {
                let expected = self.resolve_type(ty);
                match iter {
                    ForIter::Expr(e) => {
                        let ity = self.check_expr(e, Some(&Ty::List(Box::new(expected.clone()))));
                        match ity {
                            Ty::List(elem) => {
                                self.expect_ty(*span, &expected, &elem, "loop variable")
                            }
                            other => self.error_ty(
                                *span,
                                "E0212",
                                format!("`for` needs a list, got {other}"),
                                "iterate a `[T]` value, or use `for i: i64 in a..b`",
                                "[T]",
                                other.to_string(),
                            ),
                        }
                    }
                    ForIter::Range {
                        start,
                        end,
                        span: rspan,
                    } => {
                        let a = self.check_expr(start, Some(&Ty::I64));
                        let b = self.check_expr(end, Some(&Ty::I64));
                        self.expect_ty(*rspan, &Ty::I64, &a, "range start");
                        self.expect_ty(*rspan, &Ty::I64, &b, "range end");
                        self.expect_ty(*span, &Ty::I64, &expected, "range loop variable");
                    }
                }
                self.scopes.push(HashMap::new());
                self.declare(name, expected, false, *span);
                if let Some(filter) = filter {
                    let fty = self.check_expr(filter, Some(&Ty::Bool));
                    self.expect_ty(*span, &Ty::Bool, &fty, "where clause");
                }
                self.in_loop += 1;
                self.check_block(body, false);
                self.in_loop -= 1;
                self.scopes.pop();
            }
            Stmt::Match {
                scrutinee,
                arms,
                span,
            } => self.check_match(scrutinee, arms, *span),
            Stmt::Expr { expr, span } => {
                let ty = self.check_expr(expr, None);
                if self.repl_main && self.scopes.len() == 1 {
                    self.last_expr_ty = Some(ty.clone());
                }
                if ty.is_result() && !(self.repl_main && self.scopes.len() == 1) {
                    self.error(
                        *span,
                        "E0213",
                        format!("unused `{ty}` value"),
                        "consume it with `?`, `match`, or `return`",
                    );
                }
            }
        }
    }

    fn check_match(&mut self, scrutinee: &Expr, arms: &[MatchArm], span: Span) {
        let sty = self.check_expr(scrutinee, None);
        let mut seen = HashSet::new();
        let mut wildcard = false;
        for arm in arms {
            self.scopes.push(HashMap::new());
            match &arm.pattern {
                Pattern::Wildcard { .. } => wildcard = true,
                Pattern::Bool { value, span } => {
                    self.expect_ty(*span, &Ty::Bool, &sty, "match");
                    seen.insert(value.to_string());
                }
                Pattern::Variant {
                    name,
                    binding,
                    span: pspan,
                } => {
                    if let Ty::Result(inner) = &sty {
                        match name.as_str() {
                            "Ok" => {
                                seen.insert("Ok".into());
                                if let Some((b, ty)) = binding.first() {
                                    let expected = self.resolve_type(ty);
                                    self.expect_ty(*pspan, inner, &expected, "Ok payload");
                                    self.declare(b, expected, false, *pspan);
                                } else if **inner != Ty::Void {
                                    self.error(
                                        *pspan,
                                        "E0214",
                                        "Ok payload must be typed",
                                        format!("write `Ok(value: {inner})`"),
                                    );
                                }
                            }
                            "Err" => {
                                seen.insert("Err".into());
                                if let Some((b, ty)) = binding.first() {
                                    let expected = self.resolve_type(ty);
                                    self.expect_ty(*pspan, &Ty::Error, &expected, "Err payload");
                                    self.declare(b, expected, false, *pspan);
                                } else {
                                    self.error(
                                        *pspan,
                                        "E0214",
                                        "Err payload must be typed",
                                        "write `Err(error: Error)`",
                                    );
                                }
                            }
                            other => self.error(
                                *pspan,
                                "E0215",
                                format!("`!T` is matched with `Ok` and `Err`, not `{other}`"),
                                "use `Ok(value: T)` and `Err(error: Error)`",
                            ),
                        }
                    } else if let Ty::Enum(en) = &sty {
                        if let Some(variants) = self.enums.get(en).cloned() {
                            if let Some((_, payload)) = variants.iter().find(|(n, _)| n == name) {
                                seen.insert(name.clone());
                                match (payload.is_empty(), binding.is_empty()) {
                                    (false, false) => {
                                        if payload.len() != binding.len() {
                                            self.error(
                                                *pspan,
                                                "E0214",
                                                format!(
                                                    "variant `{name}` has {} payload fields",
                                                    payload.len()
                                                ),
                                                format!(
                                                    "write `{name}({})`",
                                                    payload
                                                        .iter()
                                                        .map(|(n, t)| format!("{n}: {t}"))
                                                        .collect::<Vec<_>>()
                                                        .join(", ")
                                                ),
                                            );
                                        }
                                        for ((b, ty), (fname, pty)) in
                                            binding.iter().zip(payload.iter())
                                        {
                                            if b != fname {
                                                self.error(
                                                    *pspan,
                                                    "E0214",
                                                    format!(
                                                        "payload field `{fname}` expected, got `{b}`"
                                                    ),
                                                    format!("bind `{fname}`"),
                                                );
                                            }
                                            let expected = self.resolve_type(ty);
                                            self.expect_ty(*pspan, pty, &expected, "match payload");
                                            self.declare(b, expected, false, *pspan);
                                        }
                                    }
                                    (false, true) => self.error(
                                        *pspan,
                                        "E0214",
                                        format!("variant `{name}` needs a typed payload"),
                                        format!(
                                            "write `{name}({})`",
                                            payload
                                                .iter()
                                                .map(|(n, t)| format!("{n}: {t}"))
                                                .collect::<Vec<_>>()
                                                .join(", ")
                                        ),
                                    ),
                                    (true, false) => self.error(
                                        *pspan,
                                        "E0216",
                                        format!("variant `{name}` has no payload"),
                                        format!("write `{name}`"),
                                    ),
                                    (true, true) => {}
                                }
                            } else {
                                self.error(
                                    *pspan,
                                    "E0217",
                                    format!("enum `{en}` has no variant `{name}`"),
                                    "use one of the declared variants",
                                );
                            }
                        }
                    } else {
                        self.error(
                            *pspan,
                            "E0218",
                            format!("cannot match on {sty}"),
                            "match an enum, `bool`, or `!T` value",
                        );
                    }
                }
            }
            match &arm.body {
                ArmBody::Expr(e) => {
                    let ty = self.check_expr(e, None);
                    if ty.is_result() {
                        self.error(
                            e.span,
                            "E0213",
                            format!("unused `{ty}` value"),
                            "consume it with `?`, `match`, or `return`",
                        );
                    }
                }
                ArmBody::Block(b) => self.check_block(b, false),
                ArmBody::Stmt(s) => self.check_stmt(s),
            }
            self.scopes.pop();
        }
        if !wildcard {
            let needed: Vec<String> = match &sty {
                Ty::Bool => vec!["true".into(), "false".into()],
                Ty::Result(_) => vec!["Ok".into(), "Err".into()],
                Ty::Enum(en) => self
                    .enums
                    .get(en)
                    .map(|vs| vs.iter().map(|(n, _)| n.clone()).collect())
                    .unwrap_or_default(),
                _ => Vec::new(),
            };
            let missing: Vec<_> = needed.into_iter().filter(|n| !seen.contains(n)).collect();
            if !missing.is_empty() {
                self.error(
                    span,
                    "E0219",
                    format!("non-exhaustive match; missing {}", missing.join(", ")),
                    format!("add arms for {}", missing.join(", ")),
                );
            }
        }
    }

    fn check_lvalue(&mut self, expr: &Expr) -> Ty {
        match &expr.kind {
            ExprKind::Ident(name) => {
                if let Some(b) = self.lookup(name) {
                    let mutable = b.mutable;
                    let ty = b.ty.clone();
                    if !mutable {
                        self.error(
                            expr.span,
                            "E0220",
                            format!("cannot reassign `let` binding `{name}`"),
                            format!("declare `{name}` with `var` if it must be reassigned"),
                        );
                    }
                    ty
                } else {
                    self.error(
                        expr.span,
                        "E0221",
                        format!("unknown name `{name}`"),
                        "declare it with `let` or `var` before assigning",
                    );
                    Ty::Unknown
                }
            }
            ExprKind::Field { base, name } => {
                let bty = self.check_expr(base, None);
                self.field_ty(&bty, name, expr.span)
            }
            ExprKind::Index { base, index } => {
                let bty = self.check_expr(base, None);
                let ity = self.check_expr(index, None);
                match bty {
                    Ty::List(elem) => {
                        self.expect_ty(index.span, &Ty::I64, &ity, "index");
                        *elem
                    }
                    Ty::Map(k, v) => {
                        self.expect_ty(index.span, &k, &ity, "map key");
                        *v
                    }
                    other => {
                        self.error(
                            expr.span,
                            "E0222",
                            format!("cannot index {other}"),
                            "index a list or map",
                        );
                        Ty::Unknown
                    }
                }
            }
            _ => {
                self.error(
                    expr.span,
                    "E0223",
                    "invalid assignment target",
                    "assign to a name, field, or index",
                );
                Ty::Unknown
            }
        }
    }

    fn check_expr(&mut self, expr: &Expr, expected: Option<&Ty>) -> Ty {
        let mut stack = Vec::new();
        let mut current = expr;
        let mut expected = expected;
        let mut ty = loop {
            while let ExprKind::Group(inner) = &current.kind {
                current = inner;
            }
            match &current.kind {
                ExprKind::Unary { op, expr: inner } => {
                    stack.push(ExprFrame::Unary {
                        op: *op,
                        span: current.span,
                    });
                    current = inner;
                    expected = None;
                }
                ExprKind::Try { expr: inner } => {
                    stack.push(ExprFrame::Try { span: current.span });
                    current = inner;
                    expected = None;
                }
                ExprKind::Binary { op, left, right } => {
                    stack.push(ExprFrame::Binary {
                        op: *op,
                        right,
                        span: current.span,
                    });
                    current = left;
                    expected = None;
                }
                ExprKind::Field { base, name } => {
                    if let Some(ty) = self.qualified_field_ty(base, name, current.span) {
                        break ty;
                    }
                    stack.push(ExprFrame::Field {
                        name,
                        span: current.span,
                    });
                    current = base;
                    expected = None;
                }
                ExprKind::Index { base, index } => {
                    stack.push(ExprFrame::Index {
                        index,
                        span: current.span,
                    });
                    current = base;
                    expected = None;
                }
                _ => break self.check_atom(current, expected),
            }
        };
        while let Some(frame) = stack.pop() {
            ty = match frame {
                ExprFrame::Unary { op, span } => self.apply_unary(op, ty, span),
                ExprFrame::Try { span } => self.apply_try(ty, span),
                ExprFrame::Binary { op, right, span } => {
                    let right_ty = self.check_expr(right, Some(&ty));
                    self.apply_binary(op, ty, right_ty, span)
                }
                ExprFrame::Field { name, span } => self.apply_field(&ty, name, span),
                ExprFrame::Index { index, span } => {
                    let index_ty = self.check_expr(index, None);
                    self.apply_index(ty, index_ty, index.span, span)
                }
            };
        }
        ty
    }

    fn qualified_field_ty(&mut self, base: &Expr, name: &str, span: Span) -> Option<Ty> {
        let ExprKind::Ident(module) = &base.kind else {
            return None;
        };
        let q = format!("{module}.{name}");
        if let Some((params, ret)) = self.fns.get(&q).cloned() {
            return Some(Ty::Fn {
                params,
                ret: Box::new(ret),
            });
        }
        if !is_stdlib_module(module) {
            return None;
        }
        let names: Vec<&str> = self.fns.keys().map(String::as_str).collect();
        let suggestion = closest_within(&q, &names, 8);
        let fix = if let Some(s) = suggestion {
            format!("did you mean `{s}`?")
        } else if let Some(s) = suggest_stdlib(&q) {
            s.to_string()
        } else {
            format!("use a declared `{module}` function")
        };
        self.error(span, "E0224", format!("unknown stdlib member `{q}`"), fix);
        Some(Ty::Unknown)
    }

    fn apply_unary(&mut self, op: UnaryOp, t: Ty, span: Span) -> Ty {
        match op {
            UnaryOp::Neg => {
                if t.is_numeric() || t == Ty::Unknown {
                    t
                } else {
                    self.error_ty(
                        span,
                        "E0231",
                        format!("cannot negate {t}"),
                        "negate an i64 or f64",
                        "i64 or f64",
                        t.to_string(),
                    );
                    Ty::Unknown
                }
            }
            UnaryOp::Not => {
                self.expect_ty(span, &Ty::Bool, &t, "!");
                Ty::Bool
            }
        }
    }

    fn apply_try(&mut self, t: Ty, span: Span) -> Ty {
        if !self.current_ret.is_result() {
            self.error(
                span,
                "E0234",
                "`?` requires the enclosing function to return `!T`",
                "change the return type to `!void` or another `!T`",
            );
        }
        match t {
            Ty::Result(inner) => *inner,
            other => {
                self.error_ty(
                    span,
                    "E0235",
                    format!("`?` needs a `!T` value, got {other}"),
                    "use `?` only on a call or value whose type is `!T`",
                    "!T",
                    other.to_string(),
                );
                Ty::Unknown
            }
        }
    }

    fn apply_binary(&mut self, op: BinaryOp, lt: Ty, rt: Ty, span: Span) -> Ty {
        match op {
            BinaryOp::Add if lt == Ty::Str && rt == Ty::Str => Ty::Str,
            BinaryOp::Add | BinaryOp::Sub | BinaryOp::Mul | BinaryOp::Div | BinaryOp::Rem => {
                if lt == rt && lt.is_numeric() {
                    lt
                } else {
                    self.error_ty(
                        span,
                        "E0232",
                        format!("cannot apply arithmetic to {lt} and {rt}"),
                        "use matching i64 or f64 operands",
                        lt.to_string(),
                        rt.to_string(),
                    );
                    Ty::Unknown
                }
            }
            BinaryOp::Eq | BinaryOp::Ne => {
                self.expect_ty(span, &lt, &rt, "comparison");
                Ty::Bool
            }
            BinaryOp::Lt | BinaryOp::Le | BinaryOp::Gt | BinaryOp::Ge => {
                if lt == rt && (lt.is_numeric() || lt == Ty::Duration || lt == Ty::Str) {
                    Ty::Bool
                } else {
                    self.error(
                        span,
                        "E0233",
                        format!("cannot compare {lt} and {rt}"),
                        "compare matching i64, f64, str, or Duration values",
                    );
                    Ty::Bool
                }
            }
            BinaryOp::And | BinaryOp::Or => {
                self.expect_ty(span, &Ty::Bool, &lt, "logical operand");
                self.expect_ty(span, &Ty::Bool, &rt, "logical operand");
                Ty::Bool
            }
        }
    }

    fn apply_field(&mut self, recv: &Ty, name: &str, span: Span) -> Ty {
        if let Some((params, ret)) = method_sig(recv, name) {
            return Ty::Fn {
                params,
                ret: Box::new(ret),
            };
        }
        self.field_ty(recv, name, span)
    }

    fn apply_index(&mut self, base: Ty, index_ty: Ty, index_span: Span, span: Span) -> Ty {
        match base {
            Ty::List(elem) => {
                self.expect_ty(index_span, &Ty::I64, &index_ty, "index");
                *elem
            }
            Ty::Map(k, v) => {
                self.expect_ty(index_span, &k, &index_ty, "map key");
                *v
            }
            other => {
                self.error(
                    span,
                    "E0222",
                    format!("cannot index {other}"),
                    "index a list or map",
                );
                Ty::Unknown
            }
        }
    }

    fn check_atom(&mut self, expr: &Expr, expected: Option<&Ty>) -> Ty {
        match &expr.kind {
            ExprKind::Int(_) => Ty::I64,
            ExprKind::Float(_, _) => Ty::F64,
            ExprKind::Bool(_) => Ty::Bool,
            ExprKind::Duration { .. } => Ty::Duration,
            ExprKind::Str(s) => {
                self.check_interpolation(s, expr.span);
                Ty::Str
            }
            ExprKind::Ident(name) => {
                if let Some(b) = self.lookup(name) {
                    b.ty.clone()
                } else if self
                    .enums
                    .values()
                    .any(|vs| vs.iter().any(|(n, p)| n == name && p.is_empty()))
                {
                    if let Some((en, _)) = self
                        .enums
                        .iter()
                        .find(|(_, vs)| vs.iter().any(|(n, p)| n == name && p.is_empty()))
                    {
                        Ty::Enum(en.clone())
                    } else {
                        Ty::Unknown
                    }
                } else if let Some((_, ret)) = self.fns.get(name) {
                    Ty::Fn {
                        params: self.fns.get(name).unwrap().0.clone(),
                        ret: Box::new(ret.clone()),
                    }
                } else if is_stdlib_module(name) {
                    Ty::Unknown
                } else if let Some(fix) = suggest_stdlib(name) {
                    self.error(expr.span, "E0224", format!("unknown name `{name}`"), fix);
                    Ty::Unknown
                } else {
                    let fix = type_name_value_fix(name).unwrap_or_else(|| {
                        self.did_you_mean(name).unwrap_or_else(|| {
                            "declare it before use, or check the spelling".into()
                        })
                    });
                    self.error(expr.span, "E0221", format!("unknown name `{name}`"), fix);
                    Ty::Unknown
                }
            }
            ExprKind::List(items) => {
                let elem = match expected {
                    Some(Ty::List(t)) => (**t).clone(),
                    _ => items
                        .first()
                        .map(|e| self.check_expr(e, None))
                        .unwrap_or(Ty::Unknown),
                };
                if items.is_empty() && matches!(elem, Ty::Unknown) {
                    self.error(
                        expr.span,
                        "E0225",
                        "cannot infer the type of an empty list",
                        "add a type, for example `let xs: [i64] = []`",
                    );
                }
                for item in items {
                    let t = self.check_expr(item, Some(&elem));
                    self.expect_ty(item.span, &elem, &t, "list element");
                }
                Ty::List(Box::new(elem))
            }
            ExprKind::Map(entries) => {
                let (k, v) = match expected {
                    Some(Ty::Map(k, v)) => ((**k).clone(), (**v).clone()),
                    _ => {
                        if let Some((ke, ve)) = entries.first() {
                            (self.check_expr(ke, None), self.check_expr(ve, None))
                        } else {
                            (Ty::Unknown, Ty::Unknown)
                        }
                    }
                };
                if entries.is_empty() && matches!(k, Ty::Unknown) {
                    self.error(
                        expr.span,
                        "E0226",
                        "cannot infer the type of an empty map",
                        "add a type, for example `let m: {str: i64} = {}`",
                    );
                }
                if !matches!(k, Ty::Str | Ty::I64 | Ty::Unknown) {
                    self.error(
                        expr.span,
                        "E0227",
                        format!("map keys must be str or i64, got {k}"),
                        "use `{str: V}` or `{i64: V}`",
                    );
                }
                for (ke, ve) in entries {
                    let kt = self.check_expr(ke, Some(&k));
                    let vt = self.check_expr(ve, Some(&v));
                    self.expect_ty(ke.span, &k, &kt, "map key");
                    self.expect_ty(ve.span, &v, &vt, "map value");
                }
                Ty::Map(Box::new(k), Box::new(v))
            }
            ExprKind::StructLit { name, fields } => {
                let Some(decl) = self.structs.get(name).cloned() else {
                    self.error(
                        expr.span,
                        "E0228",
                        format!("unknown struct `{name}`"),
                        "declare the struct or fix the type name",
                    );
                    return Ty::Unknown;
                };
                let mut seen = HashSet::new();
                for (fname, value) in fields {
                    seen.insert(fname.clone());
                    if let Some((_, fty)) = decl.iter().find(|(n, _)| n == fname) {
                        let vt = self.check_expr(value, Some(fty));
                        self.expect_ty(value.span, fty, &vt, "struct field");
                    } else {
                        self.error(
                            value.span,
                            "E0229",
                            format!("struct `{name}` has no field `{fname}`"),
                            "remove this field or use a declared field name",
                        );
                        self.check_expr(value, None);
                    }
                }
                for (fname, _) in &decl {
                    if !seen.contains(fname) {
                        self.error(
                            expr.span,
                            "E0230",
                            format!("missing field `{fname}` in `{name}` literal"),
                            format!("add `{fname}: ...`"),
                        );
                    }
                }
                if name == "Error" {
                    Ty::Error
                } else {
                    Ty::Struct(name.clone())
                }
            }
            ExprKind::Call {
                callee,
                type_args,
                args,
            } => self.check_call(expr, callee, type_args, args, expected),
            ExprKind::Unary { .. }
            | ExprKind::Try { .. }
            | ExprKind::Binary { .. }
            | ExprKind::Field { .. }
            | ExprKind::Index { .. }
            | ExprKind::Group(_) => unreachable!("expression spine is walked before atoms"),
        }
    }

    fn check_call(
        &mut self,
        expr: &Expr,
        callee: &Expr,
        type_args: &[Type],
        args: &[Arg],
        expected: Option<&Ty>,
    ) -> Ty {
        let qname = callee_name(callee);

        if qname.as_deref() == Some("json.parse") {
            if type_args.len() != 1 {
                self.error(
                    expr.span,
                    "E0236",
                    "`json.parse` needs one type argument",
                    "write `json.parse<T>(s)`",
                );
                return Ty::Unknown;
            }
            let t = self.resolve_type(&type_args[0]);
            self.check_positional(expr, args, &[Ty::Str]);
            return Ty::Result(Box::new(t));
        }
        if qname.as_deref() == Some("json.stringify") {
            if args.len() != 1 {
                self.error(
                    expr.span,
                    "E0237",
                    "`json.stringify` takes one argument",
                    "write `json.stringify(value)`",
                );
            } else {
                self.check_expr(&args[0].value, None);
            }
            return Ty::Str;
        }
        if qname.as_deref() == Some("str") {
            if args.len() != 1 {
                self.error(
                    expr.span,
                    "E0238",
                    "`str` takes one argument",
                    "write `str(value)`",
                );
            } else {
                let t = self.check_expr(&args[0].value, None);
                if !matches!(
                    t,
                    Ty::I64 | Ty::F64 | Ty::Bool | Ty::Str | Ty::Duration | Ty::Unknown
                ) {
                    self.error(
                        expr.span,
                        "E0239",
                        format!("cannot convert {t} with `str(...)`"),
                        "convert i64, f64, bool, str, or Duration",
                    );
                }
            }
            return Ty::Str;
        }
        if qname.as_deref() == Some("Ok") {
            let inner = match expected {
                Some(Ty::Result(t)) => (**t).clone(),
                _ => Ty::Unknown,
            };
            if args.len() != 1 {
                self.error(
                    expr.span,
                    "E0240",
                    "`Ok` takes one value",
                    "write `Ok(value)`",
                );
            } else if matches!(&args[0].value.kind, ExprKind::Ident(n) if n == "void") {
                self.error(
                    args[0].span,
                    "E0246",
                    "`void` is not a value, so `Ok(value: void)` is invalid",
                    "a `!void` function succeeds with `return` or by reaching the end of the body",
                );
            } else {
                let t = self.check_expr(&args[0].value, Some(&inner));
                if inner != Ty::Unknown {
                    self.expect_ty(args[0].span, &inner, &t, "Ok");
                }
            }
            return Ty::Result(Box::new(inner));
        }
        if qname.as_deref() == Some("Err") {
            if args.len() != 1 {
                self.error(
                    expr.span,
                    "E0241",
                    "`Err` takes one Error",
                    "write `Err(Error(\"msg\"))`",
                );
            } else {
                let t = self.check_expr(&args[0].value, Some(&Ty::Error));
                self.expect_ty(args[0].span, &Ty::Error, &t, "Err");
            }
            let inner = match expected {
                Some(Ty::Result(t)) => (**t).clone(),
                _ => Ty::Unknown,
            };
            return Ty::Result(Box::new(inner));
        }
        if qname.as_deref() == Some("task.spawn") {
            return self.check_task_spawn(expr, args);
        }
        if qname.as_deref() == Some("task.join") {
            if args.len() != 1 {
                self.error(
                    expr.span,
                    "E0242",
                    "`task.join` takes one handle",
                    "write `task.join(h)`",
                );
                return Ty::Unknown;
            }
            let t = self.check_expr(&args[0].value, None);
            return match t {
                Ty::Handle(inner) => *inner,
                other => {
                    self.error_ty(
                        expr.span,
                        "E0243",
                        format!("`task.join` needs a handle, got {other}"),
                        "pass the value returned by `task.spawn`",
                        "task.Handle<T>",
                        other.to_string(),
                    );
                    Ty::Unknown
                }
            };
        }
        if qname.as_deref() == Some("task.map") {
            return self.check_task_map(expr, args);
        }

        // enum variant construction
        if let Some(name) = qname.clone() {
            if let Some((en, payload)) = self.find_variant(&name) {
                if payload.is_empty() {
                    self.error(
                        expr.span,
                        "E0245",
                        format!("variant `{name}` has no payload"),
                        format!("write `{name}` without parentheses"),
                    );
                } else if args.len() != payload.len() {
                    self.error(
                        expr.span,
                        "E0244",
                        format!(
                            "variant `{name}` takes {} payload field{}",
                            payload.len(),
                            if payload.len() == 1 { "" } else { "s" }
                        ),
                        format!(
                            "write `{name}({})`",
                            payload
                                .iter()
                                .map(|(n, _)| format!("{n}: value"))
                                .collect::<Vec<_>>()
                                .join(", ")
                        ),
                    );
                } else {
                    for (arg, (fname, pty)) in args.iter().zip(payload.iter()) {
                        if arg.name.as_deref() != Some(fname.as_str()) {
                            self.error(
                                arg.span,
                                "E0244",
                                format!("variant `{name}` expects field `{fname}`"),
                                format!("write `{fname}: ...`"),
                            );
                        }
                        let t = self.check_expr(&arg.value, Some(pty));
                        self.expect_ty(arg.span, pty, &t, "variant payload");
                    }
                }
                return Ty::Enum(en);
            }
        }

        // method call: recv.name(args)
        if let ExprKind::Field { base, name } = &callee.kind {
            if !matches!(&base.kind, ExprKind::Ident(m) if self.fns.contains_key(&format!("{m}.{name}")))
            {
                let recv = self.check_expr(base, None);
                if name == "sort_by" {
                    return self.check_sort_by(expr, &recv, args);
                }
                if let Some((params, ret)) = method_sig(&recv, name) {
                    self.check_positional(expr, args, &params);
                    return ret;
                }
                if !matches!(recv, Ty::Unknown) {
                    self.error(
                        expr.span,
                        "E0258",
                        format!("`{recv}` has no method `{name}`"),
                        "use a method that exists on this type, such as `len()` or `push()`",
                    );
                    for a in args {
                        self.check_expr(&a.value, None);
                    }
                    return Ty::Unknown;
                }
            }
        }

        let cty = self.check_expr(callee, None);
        match cty {
            Ty::Fn { params, ret } => {
                self.check_positional(expr, args, &params);
                *ret
            }
            Ty::Unknown => {
                for a in args {
                    self.check_expr(&a.value, None);
                }
                Ty::Unknown
            }
            other => {
                self.error(
                    expr.span,
                    "E0246",
                    format!("cannot call {other}"),
                    "call a function or method",
                );
                Ty::Unknown
            }
        }
    }

    fn check_sort_by(&mut self, expr: &Expr, recv: &Ty, args: &[Arg]) -> Ty {
        let Ty::List(elem) = recv else {
            self.error(
                expr.span,
                "E0258",
                format!("`{recv}` has no method `sort_by`"),
                "use `sort_by` on a list",
            );
            return Ty::Unknown;
        };
        if args.len() != 1 {
            self.error(
                expr.span,
                "E0244",
                "`sort_by` takes one named function",
                "write `xs.sort_by(key)`",
            );
            return Ty::Void;
        }
        let fname = match &args[0].value.kind {
            ExprKind::Ident(n) => n.clone(),
            _ => {
                self.error(
                    args[0].span,
                    "E0248",
                    "`sort_by` needs a named function",
                    "pass a function name, not a closure",
                );
                return Ty::Void;
            }
        };
        let Some((params, ret)) = self.fns.get(&fname).cloned() else {
            self.error(
                args[0].span,
                "E0221",
                format!("unknown name `{fname}`"),
                "declare the key function before sorting",
            );
            return Ty::Void;
        };
        if params.len() != 1 || params[0] != **elem {
            self.error(
                args[0].span,
                "E0301",
                format!("`{fname}` must take one {elem}"),
                format!("write `fn {fname}(x: {elem}) -> ...`"),
            );
        }
        if !ret.is_comparable() {
            self.error(
                args[0].span,
                "E0301",
                format!("sort key `{fname}` must return an orderable type"),
                "return i64, f64, bool, str, or Duration",
            );
        }
        Ty::Void
    }

    fn check_task_spawn(&mut self, expr: &Expr, args: &[Arg]) -> Ty {
        if args.len() != 2 {
            self.error(
                expr.span,
                "E0247",
                "`task.spawn` takes a function and one argument",
                "write `task.spawn(work, arg)` with a named function",
            );
            return Ty::Handle(Box::new(Ty::Unknown));
        }
        let fname = match &args[0].value.kind {
            ExprKind::Ident(n) => n.clone(),
            _ => {
                self.error(
                    args[0].span,
                    "E0248",
                    "`task.spawn` needs a named function",
                    "pass a function name, not a closure",
                );
                return Ty::Handle(Box::new(Ty::Unknown));
            }
        };
        let Some((params, ret)) = self.fns.get(&fname).cloned() else {
            self.error(
                args[0].span,
                "E0221",
                format!("unknown name `{fname}`"),
                "declare the function before spawning it",
            );
            return Ty::Handle(Box::new(Ty::Unknown));
        };
        if params.len() != 1 {
            self.error(
                args[0].span,
                "E0249",
                format!("`{fname}` must take exactly one argument to be spawned"),
                "give the function a single parameter",
            );
        } else {
            let t = self.check_expr(&args[1].value, Some(&params[0]));
            self.expect_ty(args[1].span, &params[0], &t, "task argument");
        }
        Ty::Handle(Box::new(ret))
    }

    fn check_task_map(&mut self, expr: &Expr, args: &[Arg]) -> Ty {
        if args.len() != 2 && args.len() != 3 {
            self.error(
                expr.span,
                "E0250",
                "`task.map` takes a list, a function, and an optional worker count",
                "write `task.map(xs, work)` or `task.map(xs, work, workers)`",
            );
            return Ty::Unknown;
        }
        if args.len() == 3 {
            let workers = self.check_expr(&args[2].value, Some(&Ty::I64));
            self.expect_ty(args[2].span, &Ty::I64, &workers, "task.map workers");
        }
        let list_ty = self.check_expr(&args[0].value, None);
        let fname = match &args[1].value.kind {
            ExprKind::Ident(n) => n.clone(),
            _ => {
                self.error(
                    args[1].span,
                    "E0248",
                    "`task.map` needs a named function",
                    "pass a function name, not a closure",
                );
                return Ty::Unknown;
            }
        };
        let Some((params, ret)) = self.fns.get(&fname).cloned() else {
            self.error(
                args[1].span,
                "E0221",
                format!("unknown name `{fname}`"),
                "declare the function before mapping it",
            );
            return Ty::Unknown;
        };
        match list_ty {
            Ty::List(elem) => {
                if params.len() != 1 {
                    self.error(
                        args[1].span,
                        "E0249",
                        format!("`{fname}` must take exactly one argument"),
                        "give the function a single parameter",
                    );
                } else {
                    self.expect_ty(args[0].span, &params[0], &elem, "task.map element");
                }
                Ty::List(Box::new(ret))
            }
            other => {
                self.error_ty(
                    args[0].span,
                    "E0251",
                    format!("`task.map` needs a list, got {other}"),
                    "pass a `[T]` as the first argument",
                    "[T]",
                    other.to_string(),
                );
                Ty::Unknown
            }
        }
    }

    fn check_positional(&mut self, expr: &Expr, args: &[Arg], params: &[Ty]) {
        if args.len() != params.len() {
            self.error(
                expr.span,
                "E0252",
                format!("expected {} argument(s), got {}", params.len(), args.len()),
                format!("pass {} argument(s)", params.len()),
            );
        }
        for (i, arg) in args.iter().enumerate() {
            let expected = params.get(i);
            let t = self.check_expr(&arg.value, expected);
            if let Some(expected) = expected {
                if *expected != Ty::Unknown {
                    self.expect_ty(arg.span, expected, &t, "argument");
                }
            }
        }
    }

    fn check_interpolation(&mut self, s: &str, span: Span) {
        let chars: Vec<char> = s.chars().collect();
        let mut i = 0;
        while i < chars.len() {
            if chars[i] == '{' {
                let start = i + 1;
                i += 1;
                while i < chars.len() && chars[i] != '}' {
                    i += 1;
                }
                if i >= chars.len() {
                    self.error(
                        span,
                        "E0253",
                        "unterminated interpolation in string",
                        "close `{` with `}` or write `\\{` for a literal brace",
                    );
                    return;
                }
                let expr: String = chars[start..i].iter().collect();
                if expr.is_empty() {
                    self.error(
                        span,
                        "E0254",
                        "empty interpolation `{}`",
                        "put a name or field inside `{}`, or write `\\{\\}`",
                    );
                } else {
                    self.check_interp_expr(&expr, span);
                }
            }
            i += 1;
        }
    }

    fn check_interp_expr(&mut self, expr: &str, span: Span) {
        let lexed = crate::lexer::lex(&self.file, expr);
        if !lexed.diagnostics.is_empty() {
            self.error(
                span,
                "E0255",
                format!("invalid interpolation `{{{expr}}}`"),
                "use `{name}`, `{name.field}`, `{xs[0]}`, `{s.trim()}`, or `{f(x)}`",
            );
            return;
        }
        let parsed = crate::parser::parse_expression(&self.file, lexed.tokens);
        if !parsed.diagnostics.is_empty() {
            self.diagnostics.extend(parsed.diagnostics);
            return;
        }
        let Some(parsed_expr) = parsed.expr else {
            self.error(
                span,
                "E0255",
                format!("invalid interpolation `{{{expr}}}`"),
                "use `{name}`, `{name.field}`, `{xs[0]}`, `{s.trim()}`, or `{f(x)}`",
            );
            return;
        };
        let ty = self.check_expr(&parsed_expr, None);
        if !matches!(
            ty,
            Ty::I64 | Ty::F64 | Ty::Bool | Ty::Str | Ty::Duration | Ty::Unknown
        ) {
            self.error(
                span,
                "E0256",
                format!("cannot interpolate {ty}"),
                "interpolate i64, f64, bool, str, Duration, or a field of those types",
            );
        }
    }

    fn field_ty(&mut self, base: &Ty, name: &str, span: Span) -> Ty {
        match base {
            Ty::Error => {
                if let Some(fields) = self.structs.get("Error") {
                    if let Some((_, t)) = fields.iter().find(|(n, _)| n == name) {
                        return t.clone();
                    }
                }
                self.error(
                    span,
                    "E0257",
                    format!("`Error` has no field `{name}`"),
                    "use `error.msg` or `error.code`",
                );
                Ty::Unknown
            }
            Ty::Struct(s) => {
                if let Some(fields) = self.structs.get(s) {
                    if let Some((_, t)) = fields.iter().find(|(n, _)| n == name) {
                        return t.clone();
                    }
                }
                self.error(
                    span,
                    "E0257",
                    format!("`{base}` has no field `{name}`"),
                    "use a declared field name",
                );
                Ty::Unknown
            }
            Ty::Unknown => Ty::Unknown,
            other => {
                self.error(
                    span,
                    "E0258",
                    format!("`{other}` has no field `{name}`"),
                    "use a method call like `value.len()` or a struct field",
                );
                Ty::Unknown
            }
        }
    }

    fn resolve_type(&mut self, ty: &Type) -> Ty {
        match &ty.kind {
            TypeKind::List(inner) => Ty::List(Box::new(self.resolve_type(inner))),
            TypeKind::Map { key, value } => Ty::Map(
                Box::new(self.resolve_type(key)),
                Box::new(self.resolve_type(value)),
            ),
            TypeKind::Result(inner) => Ty::Result(Box::new(self.resolve_type(inner))),
            TypeKind::Named { name, args } => match name.as_str() {
                "i64" => Ty::I64,
                "f64" => Ty::F64,
                "bool" => Ty::Bool,
                "str" => Ty::Str,
                "void" => Ty::Void,
                "Duration" => Ty::Duration,
                "Error" => Ty::Error,
                "task.Handle" => {
                    if args.is_empty() {
                        self.error(
                            ty.span,
                            "E0260",
                            "task.Handle needs its result type",
                            "task.Handle needs its result type, e.g. task.Handle<i64>",
                        );
                        Ty::Handle(Box::new(Ty::Unknown))
                    } else {
                        Ty::Handle(Box::new(self.resolve_type(&args[0])))
                    }
                }
                other => {
                    if self.structs.contains_key(other) {
                        Ty::Struct(other.to_string())
                    } else if self.enums.contains_key(other) {
                        Ty::Enum(other.to_string())
                    } else {
                        self.error(
                            ty.span,
                            "E0259",
                            format!("unknown type `{other}`"),
                            "use a primitive, `[T]`, `{K: V}`, `!T`, or a declared struct/enum",
                        );
                        Ty::Unknown
                    }
                }
            },
        }
    }

    fn find_variant(&self, name: &str) -> Option<(String, Vec<(String, Ty)>)> {
        for (en, vs) in &self.enums {
            if let Some((_, payload)) = vs.iter().find(|(n, _)| n == name) {
                return Some((en.clone(), payload.clone()));
            }
        }
        None
    }

    fn declare(&mut self, name: &str, ty: Ty, mutable: bool, span: Span) {
        if self.scopes.last().unwrap().contains_key(name) {
            self.error(
                span,
                "E0260",
                format!("`{name}` is already declared in this block"),
                "use a different name, or assign with `=` if it is `var`",
            );
            return;
        }
        self.scopes
            .last_mut()
            .unwrap()
            .insert(name.to_string(), Binding { ty, mutable });
    }

    fn lookup(&self, name: &str) -> Option<&Binding> {
        for scope in self.scopes.iter().rev() {
            if let Some(b) = scope.get(name) {
                return Some(b);
            }
        }
        None
    }

    fn expect_ty(&mut self, span: Span, expected: &Ty, actual: &Ty, what: &str) {
        if expected == &Ty::Unknown || actual == &Ty::Unknown || expected == actual {
            return;
        }
        let fix = match (expected, actual) {
            (Ty::I64, Ty::Str) => {
                "convert the value with `i64.parse(...)`, or change the declared type to `str`"
                    .into()
            }
            (Ty::F64, Ty::Str) => {
                "convert the value with `f64.parse(...)`, or change the declared type to `str`"
                    .into()
            }
            (Ty::Str, Ty::I64 | Ty::F64 | Ty::Bool | Ty::Duration) => {
                format!(
                    "convert the value with `str(...)`, or change the declared type to `{actual}`"
                )
            }
            (Ty::Handle(inner), Ty::Handle(_)) if matches!(**inner, Ty::Unknown) => {
                format!("change the declared type to `{actual}`")
            }
            _ => format!(
                "change the declared type to `{actual}`, or convert the {what} to `{expected}`"
            ),
        };
        self.error_ty(
            span,
            "E0301",
            format!("expected {expected}, got {actual}"),
            fix,
            expected.to_string(),
            actual.to_string(),
        );
    }

    fn did_you_mean(&self, name: &str) -> Option<String> {
        let mut names: Vec<String> = self.fns.keys().cloned().collect();
        names.extend(
            [
                "print", "Error", "str", "fs", "env", "proc", "time", "json", "http", "task",
            ]
            .into_iter()
            .map(str::to_string),
        );
        for scope in &self.scopes {
            names.extend(scope.keys().cloned());
        }
        closest(name, &names.iter().map(String::as_str).collect::<Vec<_>>())
            .map(|s| format!("did you mean `{s}`?"))
    }

    fn error(
        &mut self,
        span: Span,
        code: &'static str,
        message: impl Into<String>,
        fix: impl Into<String>,
    ) {
        self.diagnostics.push(Diagnostic::error(
            code,
            self.file.clone(),
            span,
            message,
            fix,
        ));
    }

    fn error_ty(
        &mut self,
        span: Span,
        code: &'static str,
        message: impl Into<String>,
        fix: impl Into<String>,
        expected: impl Into<String>,
        actual: impl Into<String>,
    ) {
        self.diagnostics.push(
            Diagnostic::error(code, self.file.clone(), span, message, fix)
                .with_expected_actual(expected, actual),
        );
    }
}

fn callee_name(expr: &Expr) -> Option<String> {
    match &expr.kind {
        ExprKind::Ident(n) => Some(n.clone()),
        ExprKind::Field { base, name } => {
            if let ExprKind::Ident(m) = &base.kind {
                Some(format!("{m}.{name}"))
            } else {
                None
            }
        }
        _ => None,
    }
}

fn type_name_value_fix(name: &str) -> Option<String> {
    Some(
        match name {
            "i64" => "i64 is a type, not a value; convert with `i64.parse(s)` or `i64.from_f64(x)`",
            "f64" => "f64 is a type, not a value; convert with `f64.parse(s)` or `f64.from_i64(x)`",
            "str" => "str is a type, not a value; convert with `str(x)`",
            "bool" => "bool is a type, not a value; write `true` or `false`",
            "void" => "void is a return type, not a value",
            "Duration" => "Duration is a type, not a value; write a duration literal such as `1s`",
            _ => return None,
        }
        .into(),
    )
}

fn is_stdlib_module(name: &str) -> bool {
    matches!(
        name,
        "fs" | "env" | "proc" | "time" | "json" | "http" | "task"
    )
}

fn closest<'a>(name: &str, candidates: &[&'a str]) -> Option<&'a str> {
    closest_within(name, candidates, 3)
}

fn closest_within<'a>(name: &str, candidates: &[&'a str], max: usize) -> Option<&'a str> {
    let mut best = None;
    let mut best_d = max;
    for cand in candidates {
        let d = edit_distance(name, cand);
        if d < best_d {
            best_d = d;
            best = Some(*cand);
        }
    }
    best
}

fn edit_distance(a: &str, b: &str) -> usize {
    let a: Vec<char> = a.chars().collect();
    let b: Vec<char> = b.chars().collect();
    let mut prev: Vec<usize> = (0..=b.len()).collect();
    let mut cur = vec![0; b.len() + 1];
    for (i, ca) in a.iter().enumerate() {
        cur[0] = i + 1;
        for (j, cb) in b.iter().enumerate() {
            let cost = if ca == cb { 0 } else { 1 };
            cur[j + 1] = (prev[j + 1] + 1).min(cur[j] + 1).min(prev[j] + cost);
        }
        std::mem::swap(&mut prev, &mut cur);
    }
    prev[b.len()]
}

fn block_returns(block: &Block) -> bool {
    block.stmts.iter().any(stmt_returns)
}

fn stmt_returns(stmt: &Stmt) -> bool {
    let mut stmt = stmt;
    loop {
        match stmt {
            Stmt::Return { .. } => return true,
            Stmt::If {
                then_block,
                else_branch: Some(ElseBranch::Else(b)),
                ..
            } => return block_returns(then_block) && block_returns(b),
            Stmt::If {
                then_block,
                else_branch: Some(ElseBranch::ElseIf(s)),
                ..
            } => {
                if !block_returns(then_block) {
                    return false;
                }
                stmt = s;
            }
            Stmt::Match { arms, .. } => {
                return arms.iter().all(|a| match &a.body {
                    ArmBody::Block(b) => block_returns(b),
                    ArmBody::Stmt(s) => stmt_returns(s),
                    ArmBody::Expr(_) => false,
                });
            }
            _ => return false,
        }
    }
}

pub fn compile_check(file: &str, source: &str) -> (Vec<Diagnostic>, Program) {
    compile_check_with(file, source, false)
}

pub fn compile_check_with(file: &str, source: &str, repl: bool) -> (Vec<Diagnostic>, Program) {
    let lexed = crate::lexer::lex(file, source);
    let parsed = crate::parser::parse(file, lexed.tokens);
    let mut diagnostics = lexed.diagnostics;
    diagnostics.extend(parsed.diagnostics);
    if diagnostics.is_empty() {
        let checked = check_with(file, &parsed.program, repl);
        diagnostics.extend(checked.diagnostics);
    }
    (diagnostics, parsed.program)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::diag::render_json;

    fn diags(source: &str) -> Vec<Diagnostic> {
        compile_check("t.rodeo", source).0
    }

    #[test]
    fn accepts_hello() {
        let d = diags("fn main() -> !void {\n    print(\"hello\")\n}\n");
        assert!(d.is_empty(), "{d:?}");
    }

    #[test]
    fn rejects_type_mismatch_with_fix() {
        let d = diags("fn main() -> void {\n    let n: i64 = \"x\"\n}\n");
        assert!(d.iter().any(|x| x.code == "E0301"));
        assert!(d
            .iter()
            .any(|x| x.fix.contains("convert") || x.expected.is_some()));
    }

    #[test]
    fn unused_result_must_be_consumed() {
        let d = diags("fn main() -> !void {\n    fs.read(\"a.txt\")\n}\n");
        assert!(d.iter().any(|x| x.code == "E0213"));
    }

    #[test]
    fn question_requires_result_function() {
        let d = diags("fn main() -> void {\n    let s: str = fs.read(\"a.txt\")?\n}\n");
        assert!(d.iter().any(|x| x.code == "E0234"));
    }

    #[test]
    fn json_output_contains_fix() {
        let d = diags("fn main() -> void {\n    let n: i64 = true\n}\n");
        let json = render_json("t.rodeo", &d);
        assert!(json.contains("\"fix\""));
        assert!(json.contains("\"ok\": false"));
    }

    #[test]
    fn accepts_struct_methods_and_for() {
        let d = diags(
            "struct Repo { name: str, stars: i64 }\nfn main() -> void {\n    var repos: [Repo] = []\n    repos.push(Repo { name: \"rodeo\", stars: 1 })\n    for repo: Repo in repos where repo.stars > 0 {\n        print(repo.name)\n    }\n}\n",
        );
        assert!(d.is_empty(), "{d:?}");
    }

    #[test]
    fn long_infix_chain_type_checks() {
        let sum = vec!["1"; 3000].join(" + ");
        let d = diags(&format!(
            "fn main() -> !void {{\n    let n: i64 = {sum}\n    print(str(n))\n}}\n"
        ));
        assert!(d.is_empty(), "{d:?}");
    }

    #[test]
    fn long_else_if_chain_type_checks() {
        let mut src = String::from("fn main() -> void {\n    if false {\n    }");
        for _ in 0..3000 {
            src.push_str(" else if false {\n    }");
        }
        src.push_str("\n}\n");
        let d = diags(&src);
        assert!(d.is_empty(), "{d:?}");
    }

    #[test]
    fn long_field_chain_is_a_diagnostic() {
        let fields = ".x".repeat(3000);
        let d = diags(&format!(
            "fn main() -> !void {{\n    print(str(a{fields}))\n}}\n"
        ));
        assert!(d.iter().any(|x| x.code == "E0221"), "{d:?}");
        let json = render_json("t.rodeo", &d);
        assert!(json.contains("\"code\": \"E0221\""), "{json}");
        assert!(json.contains("\"ok\": false"), "{json}");
    }

    #[test]
    fn long_index_chain_is_a_diagnostic() {
        let indexes = "[0]".repeat(3000);
        let d = diags(&format!(
            "fn main() -> !void {{\n    print(str(xs{indexes}))\n}}\n"
        ));
        assert!(
            d.iter().any(|x| x.code == "E0221" || x.code == "E0222"),
            "{d:?}"
        );
    }

    #[test]
    fn long_try_chain_is_a_diagnostic() {
        let tries = "?".repeat(3000);
        let d = diags(&format!(
            "fn main() -> !void {{\n    let r: !i64 = Ok(1)\n    print(str(r{tries}))\n}}\n"
        ));
        assert!(d.iter().any(|x| x.code == "E0235"), "{d:?}");
    }
}
