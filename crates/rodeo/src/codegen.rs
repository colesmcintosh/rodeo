use crate::ast::*;
use crate::lexer::DurationUnit;
use std::collections::{HashMap, HashSet};
use std::fmt::Write as _;

pub fn emit_c(program: &Program) -> String {
    emit_c_with_epilogue(program, None)
}

/// Emit C, optionally running `epilogue` at every exit from `main`.
pub fn emit_c_with_epilogue(program: &Program, epilogue: Option<&str>) -> String {
    let mut g = Gen {
        out: String::new(),
        tmp: 0,
        enums: HashMap::new(),
        structs: HashMap::new(),
        field_tys: HashMap::new(),
        current_ret: None,
        main_epilogue: epilogue.map(str::to_string),
        in_main: false,
        json_ids: HashMap::new(),
        json_protos: String::new(),
        json_defs: String::new(),
        natives: HashMap::new(),
        fns: HashMap::new(),
        current_native_abi: false,
        cached_sort_shadowed: false,
        locals: HashMap::new(),
        unbox: epilogue.is_none(),
        stream_lets: HashMap::new(),
        stream_uses: HashMap::new(),
        interp_lets: HashMap::new(),
        interp_only: HashMap::new(),
        loops: Vec::new(),
    };
    g.collect(program);
    g.out.push_str("#include \"rodeo_rt.h\"\n\n");
    for item in &program.items {
        if let Item::Fn(f) = item {
            let sig = g.fns.get(&f.name).cloned().unwrap_or(FnSig {
                params: vec![],
                ret_native: None,
                ret_void: true,
                native_abi: false,
                cache_sort_key: false,
            });
            if sig.native_abi {
                let _ = writeln!(
                    g.out,
                    "static {} rd_impl_{}({});",
                    native_ret_c(&sig),
                    sanitize(&f.name),
                    native_params_decl(f)
                );
            }
            let _ = writeln!(
                g.out,
                "RdVal rd_fn_{}({});",
                sanitize(&f.name),
                params_decl(f)
            );
        }
    }
    g.out.push('\n');
    let mut body = String::new();
    std::mem::swap(&mut g.out, &mut body);
    for item in &program.items {
        if let Item::Fn(f) = item {
            g.emit_fn(f);
        }
    }
    std::mem::swap(&mut g.out, &mut body);
    g.out.push_str(&g.json_protos);
    g.out.push_str(&body);
    g.out.push_str(&g.json_defs);
    g.out.push_str(
        "int main(int argc, char **argv) {\n    rd_init(argc, argv);\n    return rd_main_status(rd_fn_main());\n}\n",
    );
    g.out
}

const CACHED_SORT: &str = "rd_list_sort_by_cached";

struct Gen {
    out: String,
    tmp: u32,
    enums: HashMap<String, String>,
    structs: HashMap<String, Vec<String>>,
    field_tys: HashMap<String, Vec<(String, Type)>>,
    current_ret: Option<Type>,
    main_epilogue: Option<String>,
    in_main: bool,
    json_ids: HashMap<String, u32>,
    json_protos: String,
    json_defs: String,
    natives: HashMap<String, Native>,
    fns: HashMap<String, FnSig>,
    current_native_abi: bool,
    // Conservative for the rest of the function. The locals map omits match
    // bindings and can lose outer names when a loop variable goes out of scope.
    cached_sort_shadowed: bool,
    locals: HashMap<String, Type>,
    /// REPL snapshots read locals by their Rodeo names as `RdVal`. Keep boxed
    /// locals when an epilogue is present so those names stay valid.
    unbox: bool,
    stream_lets: HashMap<String, StreamSrc>,
    stream_uses: HashMap<String, StreamUse>,
    interp_lets: HashMap<String, String>,
    interp_only: HashMap<String, bool>,
    loops: Vec<LoopKind>,
}

#[derive(Clone)]
enum LoopKind {
    Plain,
    Stream {
        at_end: String,
        i: String,
        start: String,
        needle: String,
    },
}

#[derive(Clone)]
struct StreamSrc {
    text: Expr,
    sep: Option<Expr>,
    lines: bool,
}

#[derive(Clone)]
struct FnSig {
    params: Vec<Option<Native>>,
    ret_native: Option<Native>,
    ret_void: bool,
    native_abi: bool,
    cache_sort_key: bool,
}

// Only a single, read-only return expression. In particular, a call can
// mutate the input or print, even when hidden inside string interpolation.
fn cacheable_sort_key(f: &FnDecl) -> bool {
    let [param] = f.params.as_slice() else {
        return false;
    };
    let [Stmt::Return {
        value: Some(expr), ..
    }] = f.body.stmts.as_slice()
    else {
        return false;
    };
    // NaN does not give rd_val_cmp a total ordering.
    if !matches!(&f.ret.kind, TypeKind::Named { name, .. }
        if matches!(name.as_str(), "i64" | "bool" | "Duration" | "str"))
    {
        return false;
    }
    fn read_only(expr: &Expr, param: &str) -> bool {
        match &expr.kind {
            ExprKind::Ident(name) => name == param,
            ExprKind::Int(_)
            | ExprKind::Float(_, _)
            | ExprKind::Bool(_)
            | ExprKind::Duration { .. } => true,
            ExprKind::Field { base, .. }
            | ExprKind::Group(base)
            | ExprKind::Unary { expr: base, .. } => read_only(base, param),
            ExprKind::Binary { left, right, .. } => {
                read_only(left, param) && read_only(right, param)
            }
            _ => false,
        }
    }
    let ExprKind::Str(text) = &expr.kind else {
        return read_only(expr, &param.name);
    };
    let mut rest = text.as_str();
    while let Some((literal, tail)) = rest.split_once('{') {
        let Some((src, next)) = tail.split_once('}') else {
            return false;
        };
        let lexed = crate::lexer::lex("interp", src);
        let parsed = crate::parser::parse_expression("interp", lexed.tokens);
        let Some(part) = parsed.expr else {
            return false;
        };
        if !lexed.diagnostics.is_empty()
            || !parsed.diagnostics.is_empty()
            || !read_only(&part, &param.name)
        {
            return false;
        }
        // emit_string appends to the first piece. A parameter or field may
        // supply borrowed string storage, including through parentheses.
        if rest == text
            && literal.is_empty()
            && !next.is_empty()
            && matches!(
                part.kind,
                ExprKind::Ident(_) | ExprKind::Field { .. } | ExprKind::Group(_)
            )
        {
            return false;
        }
        rest = next;
    }
    true
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Native {
    I64,
    F64,
    Bool,
}

impl Gen {
    fn collect(&mut self, program: &Program) {
        self.structs
            .insert("Error".into(), vec!["msg".into(), "code".into()]);
        self.structs.insert(
            "fs.Entry".into(),
            vec![
                "path".into(),
                "is_file".into(),
                "is_dir".into(),
                "size".into(),
            ],
        );
        self.structs.insert(
            "proc.Output".into(),
            vec!["stdout".into(), "stderr".into(), "status".into()],
        );
        self.structs.insert(
            "http.Response".into(),
            vec!["status".into(), "body".into(), "ok".into()],
        );
        self.field_tys.insert(
            "Error".into(),
            vec![
                ("msg".into(), named_ty("str")),
                ("code".into(), named_ty("str")),
            ],
        );
        self.field_tys.insert(
            "fs.Entry".into(),
            vec![
                ("path".into(), named_ty("str")),
                ("is_file".into(), named_ty("bool")),
                ("is_dir".into(), named_ty("bool")),
                ("size".into(), named_ty("i64")),
            ],
        );
        self.field_tys.insert(
            "proc.Output".into(),
            vec![
                ("stdout".into(), named_ty("str")),
                ("stderr".into(), named_ty("str")),
                ("status".into(), named_ty("i64")),
            ],
        );
        self.field_tys.insert(
            "http.Response".into(),
            vec![
                ("status".into(), named_ty("i64")),
                ("body".into(), named_ty("str")),
                ("ok".into(), named_ty("bool")),
            ],
        );
        for item in &program.items {
            match item {
                Item::Struct(s) => {
                    self.structs.insert(
                        s.name.clone(),
                        s.fields.iter().map(|f| f.name.clone()).collect(),
                    );
                    self.field_tys.insert(
                        s.name.clone(),
                        s.fields
                            .iter()
                            .map(|f| (f.name.clone(), f.ty.clone()))
                            .collect(),
                    );
                }
                Item::Enum(e) => {
                    for v in &e.variants {
                        self.enums.insert(v.name.clone(), e.name.clone());
                    }
                }
                Item::Fn(f) => {
                    let params: Vec<Option<Native>> =
                        f.params.iter().map(|p| native_of(&p.ty)).collect();
                    let ret_void = returns_voidish(&f.ret);
                    let ret_native = if ret_void { None } else { native_of(&f.ret) };
                    let native_abi = f.name != "main"
                        && params.iter().all(|p| p.is_some())
                        && (ret_void || ret_native.is_some())
                        && !is_result_type(&f.ret);
                    self.fns.insert(
                        f.name.clone(),
                        FnSig {
                            params,
                            ret_native,
                            ret_void,
                            native_abi,
                            cache_sort_key: cacheable_sort_key(f),
                        },
                    );
                }
            }
        }
    }

    fn emit_fn(&mut self, f: &FnDecl) {
        self.cached_sort_shadowed = f.params.iter().any(|p| p.name == CACHED_SORT);
        let sig = self.fns.get(&f.name).cloned();
        if sig.as_ref().is_some_and(|s| s.native_abi) {
            self.emit_native_fn(f, sig.as_ref().unwrap());
            self.emit_trampoline(f, sig.as_ref().unwrap());
            return;
        }
        self.current_ret = Some(f.ret.clone());
        self.in_main = f.name == "main";
        self.current_native_abi = false;
        self.natives.clear();
        self.locals.clear();
        self.stream_lets.clear();
        self.stream_uses = stream_uses(&f.body);
        self.interp_lets.clear();
        self.interp_only = interp_only_lets(&f.body);
        for p in &f.params {
            self.locals.insert(p.name.clone(), p.ty.clone());
        }
        let _ = writeln!(
            self.out,
            "RdVal rd_fn_{}({}) {{",
            sanitize(&f.name),
            params_decl(f)
        );
        for p in &f.params {
            if let Some(native) = native_of(&p.ty) {
                let src = sanitize(&p.name);
                let dst = native_name(&p.name);
                match native {
                    Native::I64 => {
                        let _ = writeln!(self.out, "    int64_t {dst} = {src}.as.i;");
                    }
                    Native::F64 => {
                        let _ = writeln!(self.out, "    double {dst} = {src}.as.f;");
                    }
                    Native::Bool => {
                        let _ = writeln!(self.out, "    int {dst} = {src}.as.b;");
                    }
                }
                self.natives.insert(p.name.clone(), native);
            }
        }
        self.emit_block(&f.body);
        self.emit_main_epilogue();
        if is_result_type(&f.ret) && returns_voidish(&f.ret) {
            self.out.push_str("    return rd_ok(rd_void());\n");
        } else if returns_voidish(&f.ret) {
            self.out.push_str("    return rd_void();\n");
        } else {
            self.out
                .push_str("    rd_abort(\"missing return\");\n    return rd_void();\n");
        }
        self.out.push_str("}\n\n");
        self.current_ret = None;
        self.in_main = false;
        self.current_native_abi = false;
        self.natives.clear();
    }

    fn emit_main_epilogue(&mut self) {
        if self.in_main {
            if let Some(epilogue) = self.main_epilogue.clone() {
                self.out.push_str(&epilogue);
                if !epilogue.ends_with('\n') {
                    self.out.push('\n');
                }
            }
        }
    }

    fn emit_native_fn(&mut self, f: &FnDecl, sig: &FnSig) {
        self.current_ret = Some(f.ret.clone());
        self.current_native_abi = true;
        self.natives.clear();
        self.locals.clear();
        self.stream_lets.clear();
        self.stream_uses = stream_uses(&f.body);
        self.interp_lets.clear();
        self.interp_only = interp_only_lets(&f.body);
        for p in &f.params {
            self.locals.insert(p.name.clone(), p.ty.clone());
        }
        let _ = writeln!(
            self.out,
            "static {} rd_impl_{}({}) {{",
            native_ret_c(sig),
            sanitize(&f.name),
            native_params_decl(f)
        );
        for p in &f.params {
            if let Some(native) = native_of(&p.ty) {
                self.natives.insert(p.name.clone(), native);
                let _ = writeln!(
                    self.out,
                    "    {} {} = {};",
                    native_c_type(native),
                    native_name(&p.name),
                    sanitize(&p.name)
                );
            }
        }
        self.emit_block(&f.body);
        if sig.ret_void {
            self.out.push_str("    return;\n");
        } else {
            self.out
                .push_str("    rd_abort(\"missing return\");\n    return 0;\n");
        }
        self.out.push_str("}\n\n");
        self.current_ret = None;
        self.current_native_abi = false;
        self.natives.clear();
    }

    fn emit_trampoline(&mut self, f: &FnDecl, sig: &FnSig) {
        let _ = writeln!(
            self.out,
            "RdVal rd_fn_{}({}) {{",
            sanitize(&f.name),
            params_decl(f)
        );
        let args = f
            .params
            .iter()
            .map(|p| {
                let n = sanitize(&p.name);
                match native_of(&p.ty) {
                    Some(Native::I64) => format!("{n}.as.i"),
                    Some(Native::F64) => format!("{n}.as.f"),
                    Some(Native::Bool) => format!("{n}.as.b"),
                    None => n,
                }
            })
            .collect::<Vec<_>>()
            .join(", ");
        if sig.ret_void {
            let _ = writeln!(self.out, "    rd_impl_{}({args});", sanitize(&f.name));
            if is_result_type(&f.ret) {
                self.out.push_str("    return rd_ok(rd_void());\n");
            } else {
                self.out.push_str("    return rd_void();\n");
            }
        } else if let Some(native) = sig.ret_native {
            let _ = writeln!(
                self.out,
                "    return {};",
                box_native(native, &format!("rd_impl_{}({args})", sanitize(&f.name)))
            );
        }
        self.out.push_str("}\n\n");
    }

    fn emit_block(&mut self, block: &Block) {
        for stmt in &block.stmts {
            self.emit_stmt(stmt);
        }
    }

    fn emit_stmt(&mut self, stmt: &Stmt) {
        match stmt {
            Stmt::Let {
                name, ty, value, ..
            } => {
                self.cached_sort_shadowed |= name == CACHED_SORT;
                if self.unbox {
                    if let Some(native) = native_of(ty) {
                        let dst = native_name(name);
                        if let Some((got, expr)) = self.emit_native(value) {
                            if got == native {
                                let _ = writeln!(
                                    self.out,
                                    "    {} {dst} = {expr};",
                                    native_c_type(native)
                                );
                                self.natives.insert(name.clone(), native);
                                return;
                            }
                        }
                        let v = self.emit_expr(value);
                        let field = native_field(native);
                        let _ = writeln!(
                            self.out,
                            "    {} {dst} = {v}.{field};",
                            native_c_type(native)
                        );
                        self.natives.insert(name.clone(), native);
                        self.locals.insert(name.clone(), ty.clone());
                        return;
                    }
                }
                if let Some(usage) = self.stream_uses.get(name) {
                    if let Some(src) = stream_src(value) {
                        match (usage, &src.sep) {
                            (StreamUse::Iterate, _) => {
                                self.stream_lets.insert(name.clone(), src);
                                self.locals.insert(name.clone(), ty.clone());
                                return;
                            }
                            (StreamUse::Indexed, Some(sep)) if self.unbox => {
                                let sep = self.emit_expr(sep);
                                let text = self.emit_expr(&src.text);
                                // A C11 compound literal lives until the enclosing block ends.
                                let _ = writeln!(
                                    self.out,
                                    "    RdVal {} = rd_str_split_local({text}, {sep}, &(RdLocalSplit){{0}});",
                                    sanitize(name)
                                );
                                self.locals.insert(name.clone(), ty.clone());
                                return;
                            }
                            _ => {}
                        }
                    }
                }
                if self.interp_only.get(name).copied().unwrap_or(false) {
                    if let ExprKind::Str(text) = &value.kind {
                        if text.contains('{') {
                            self.interp_lets.insert(name.clone(), text.clone());
                            self.locals.insert(name.clone(), ty.clone());
                            return;
                        }
                    }
                }
                if is_i64_list(ty)
                    && matches!(value.kind, ExprKind::List(ref items) if items.is_empty())
                {
                    let _ = writeln!(
                        self.out,
                        "    RdVal {} = rd_list_new_i64();",
                        sanitize(name)
                    );
                    self.locals.insert(name.clone(), ty.clone());
                } else {
                    let v = self.emit_expr(value);
                    let _ = writeln!(self.out, "    RdVal {} = {};", sanitize(name), v);
                    self.locals.insert(name.clone(), ty.clone());
                }
            }
            Stmt::Assign { target, value, .. } => {
                if let ExprKind::Ident(name) = &target.kind {
                    if let Some(native) = self.natives.get(name).copied() {
                        if let Some((got, expr)) = self.emit_native(value) {
                            if got == native {
                                let _ = writeln!(self.out, "    {} = {expr};", native_name(name));
                                return;
                            }
                        }
                        let v = self.emit_expr(value);
                        let _ = writeln!(
                            self.out,
                            "    {} = {v}.{};",
                            native_name(name),
                            native_field(native)
                        );
                        return;
                    }
                    let mut parts = Vec::new();
                    flatten_add(value, &mut parts);
                    if parts.len() >= 2 && matches!(&parts[0].kind, ExprKind::Ident(n) if n == name)
                    {
                        for part in parts.iter().skip(1) {
                            if self.append_interp_part(name, part) {
                                continue;
                            }
                            let rhs = self.emit_expr(part);
                            let _ = writeln!(
                                self.out,
                                "    {} = rd_str_append({}, {});",
                                sanitize(name),
                                sanitize(name),
                                rhs
                            );
                        }
                        return;
                    }
                }
                let v = self.emit_expr(value);
                self.emit_assign(target, &v);
            }
            Stmt::Return { value, .. } => {
                self.emit_main_epilogue();
                if let Some(value) = value {
                    if self.current_ret.as_ref().is_some_and(is_result_type) {
                        let v = self.emit_expr(value);
                        let tmp = self.fresh("ret");
                        let _ = writeln!(self.out, "    RdVal {tmp} = {v};");
                        let _ = writeln!(
                            self.out,
                            "    if ({tmp}.tag == RD_OK || {tmp}.tag == RD_ERR) return {tmp};"
                        );
                        let _ = writeln!(self.out, "    return rd_ok({tmp});");
                    } else if let Some(ret) = self.current_ret.as_ref().and_then(native_of) {
                        if self.emitting_native_ret() {
                            if let Some((got, expr)) = self.emit_native(value) {
                                if got == ret {
                                    let _ = writeln!(self.out, "    return {expr};");
                                    return;
                                }
                            }
                            let v = self.emit_expr(value);
                            let _ = writeln!(self.out, "    return {v}.{};", native_field(ret));
                        } else {
                            let v = self.emit_expr(value);
                            let _ = writeln!(self.out, "    return {};", v);
                        }
                    } else {
                        let v = self.emit_expr(value);
                        let _ = writeln!(self.out, "    return {};", v);
                    }
                } else if self
                    .current_ret
                    .as_ref()
                    .is_some_and(|ty| is_result_type(ty) && returns_voidish(ty))
                {
                    if self.emitting_native_void() {
                        self.out.push_str("    return;\n");
                    } else {
                        self.out.push_str("    return rd_ok(rd_void());\n");
                    }
                } else if self.emitting_native_void() {
                    self.out.push_str("    return;\n");
                } else {
                    self.out.push_str("    return rd_void();\n");
                }
            }
            Stmt::Break { .. } => self.out.push_str("    break;\n"),
            Stmt::Continue { .. } => self.emit_continue(),
            Stmt::If { .. } => {
                let mut current = stmt;
                let mut extra_closes = 0;
                loop {
                    let Stmt::If {
                        cond,
                        then_block,
                        else_branch,
                        ..
                    } = current
                    else {
                        self.emit_stmt(current);
                        break;
                    };
                    if let Some((Native::Bool, c)) = self.emit_native(cond) {
                        let _ = writeln!(self.out, "    if ({c}) {{");
                    } else {
                        let c = self.emit_expr(cond);
                        let _ = writeln!(self.out, "    if ({c}.as.b) {{");
                    }
                    self.emit_block(then_block);
                    self.out.push_str("    }");
                    match else_branch {
                        Some(ElseBranch::Else(b)) => {
                            self.out.push_str(" else {\n");
                            self.emit_block(b);
                            self.out.push_str("    }\n");
                            break;
                        }
                        Some(ElseBranch::ElseIf(s)) => {
                            self.out.push_str(" else {\n");
                            extra_closes += 1;
                            current = s;
                        }
                        None => {
                            self.out.push('\n');
                            break;
                        }
                    }
                }
                for _ in 0..extra_closes {
                    self.out.push_str("    }\n");
                }
            }
            Stmt::While { cond, body, .. } => {
                self.out.push_str("    while (1) {\n");
                if let Some((Native::Bool, c)) = self.emit_native(cond) {
                    let _ = writeln!(self.out, "        if (!({c})) break;");
                } else {
                    let c = self.emit_expr(cond);
                    let _ = writeln!(self.out, "        if (!{c}.as.b) break;");
                }
                self.loops.push(LoopKind::Plain);
                self.emit_block(body);
                self.loops.pop();
                self.out.push_str("    }\n");
            }
            Stmt::For {
                name,
                ty,
                iter,
                filter,
                body,
                ..
            } => self.emit_for(name, ty, iter, filter.as_ref(), body),
            Stmt::Match {
                scrutinee, arms, ..
            } => self.emit_match(scrutinee, arms),
            Stmt::Expr { expr, .. } => {
                let v = self.emit_expr(expr);
                let _ = writeln!(self.out, "    (void){};", v);
            }
        }
    }

    fn emit_for(
        &mut self,
        name: &str,
        ty: &Type,
        iter: &ForIter,
        filter: Option<&Expr>,
        body: &Block,
    ) {
        self.cached_sort_shadowed |= name == CACHED_SORT;
        match iter {
            ForIter::Range { start, end, .. } => {
                let a = if self.unbox {
                    self.emit_native(start)
                        .filter(|(native, _)| *native == Native::I64)
                        .map(|(_, expr)| expr)
                        .unwrap_or_else(|| format!("({}).as.i", self.emit_expr(start)))
                } else {
                    format!("({}).as.i", self.emit_expr(start))
                };
                let b = if self.unbox {
                    self.emit_native(end)
                        .filter(|(native, _)| *native == Native::I64)
                        .map(|(_, expr)| expr)
                        .unwrap_or_else(|| format!("({}).as.i", self.emit_expr(end)))
                } else {
                    format!("({}).as.i", self.emit_expr(end))
                };
                let start_tmp = self.fresh("start");
                let end_tmp = self.fresh("end");
                let i = self.fresh("i");
                let _ = writeln!(self.out, "    int64_t {start_tmp} = {a};");
                let _ = writeln!(self.out, "    int64_t {end_tmp} = {b};");
                let _ = writeln!(
                    self.out,
                    "    for (int64_t {i} = {start_tmp}; {i} < {end_tmp}; {i}++) {{"
                );
                if self.unbox {
                    let _ = writeln!(self.out, "        int64_t {} = {i};", native_name(name));
                    self.natives.insert(name.to_string(), Native::I64);
                } else {
                    let _ = writeln!(self.out, "        RdVal {} = rd_i64({i});", sanitize(name));
                }
                self.locals.insert(name.to_string(), ty.clone());
                if let Some(filter) = filter {
                    if let Some((Native::Bool, c)) = self.emit_native(filter) {
                        let _ = writeln!(self.out, "        if (!({c})) continue;");
                    } else {
                        let c = self.emit_expr(filter);
                        let _ = writeln!(self.out, "        if (!{c}.as.b) continue;");
                    }
                }
                self.loops.push(LoopKind::Plain);
                self.emit_block(body);
                self.loops.pop();
                self.natives.remove(name);
                self.out.push_str("    }\n");
            }
            ForIter::Expr(expr) => {
                if let Some(src) = self.stream_for(expr) {
                    self.emit_stream_for(name, ty, &src, filter, body);
                    return;
                }
                let list_expr = self.emit_expr(expr);
                let list = self.fresh("list");
                let _ = writeln!(self.out, "    RdVal {list} = {list_expr};");
                let i = self.fresh("i");
                let _ = writeln!(
                    self.out,
                    "    for (int64_t {i} = 0; {i} < {list}.as.list->len; {i}++) {{"
                );
                if self.unbox && is_i64_list(ty) {
                    let _ = writeln!(
                        self.out,
                        "        int64_t {} = rd_list_get_i64({list}, {i});",
                        native_name(name)
                    );
                    self.natives.insert(name.to_string(), Native::I64);
                } else if is_str_list(ty) {
                    let _ = writeln!(
                        self.out,
                        "        RdVal {}; {}.tag = RD_STR; {}.as.s = rd_list_get_str({list}, {i});",
                        sanitize(name),
                        sanitize(name),
                        sanitize(name)
                    );
                } else {
                    let _ = writeln!(
                        self.out,
                        "        RdVal {} = rd_list_get({list}, rd_i64({i}));",
                        sanitize(name)
                    );
                }
                self.locals.insert(name.to_string(), ty.clone());
                if self.unbox {
                    if let Some(native) = native_of(ty) {
                        let _ = writeln!(
                            self.out,
                            "        {} {} = {}.{};",
                            native_c_type(native),
                            native_name(name),
                            sanitize(name),
                            native_field(native)
                        );
                        self.natives.insert(name.to_string(), native);
                    }
                }
                if let Some(filter) = filter {
                    let c = self.emit_expr(filter);
                    let _ = writeln!(self.out, "        if (!{}.as.b) continue;", c);
                }
                self.loops.push(LoopKind::Plain);
                self.emit_block(body);
                self.loops.pop();
                self.natives.remove(name);
                self.locals.remove(name);
                self.out.push_str("    }\n");
            }
        }
    }

    fn emit_match(&mut self, scrutinee: &Expr, arms: &[MatchArm]) {
        let v = self.emit_expr(scrutinee);
        let _ = writeln!(self.out, "    {{ RdVal _m = {};", v);
        for (i, arm) in arms.iter().enumerate() {
            let prefix = if i == 0 { "if" } else { "else if" };
            match &arm.pattern {
                Pattern::Wildcard { .. } => {
                    let _ = writeln!(self.out, "    {prefix} (1) {{");
                }
                Pattern::Bool { value, .. } => {
                    let _ = writeln!(
                        self.out,
                        "    {prefix} (_m.tag == RD_BOOL && _m.as.b == {}) {{",
                        if *value { 1 } else { 0 }
                    );
                }
                Pattern::Variant { name, binding, .. } => {
                    self.cached_sort_shadowed |= binding.iter().any(|(b, _)| b == CACHED_SORT);
                    if name == "Ok" {
                        self.out
                            .push_str(&format!("    {prefix} (_m.tag == RD_OK) {{\n"));
                    } else if name == "Err" {
                        self.out
                            .push_str(&format!("    {prefix} (_m.tag == RD_ERR) {{\n"));
                    } else {
                        let _ = writeln!(
                            self.out,
                            "    {prefix} (_m.tag == RD_ENUM && strcmp(_m.as.st->type_name, \"{}\") == 0) {{",
                            escape_c(name)
                        );
                    }
                    if name == "Ok" {
                        if let Some((b, _)) = binding.first() {
                            let _ = writeln!(
                                self.out,
                                "        RdVal {} = rd_ok_value(_m);",
                                sanitize(b)
                            );
                        }
                    } else if name == "Err" {
                        if let Some((b, _)) = binding.first() {
                            let _ = writeln!(self.out, "        RdVal {} = _m;", sanitize(b));
                        }
                    } else {
                        for (i, (b, _)) in binding.iter().enumerate() {
                            let _ = writeln!(
                                self.out,
                                "        RdVal {} = _m.as.st->fields[{i}];",
                                sanitize(b)
                            );
                        }
                    }
                }
            }
            match &arm.body {
                ArmBody::Expr(e) => {
                    let val = self.emit_expr(e);
                    let _ = writeln!(self.out, "        (void){};", val);
                }
                ArmBody::Block(b) => self.emit_block(b),
                ArmBody::Stmt(s) => self.emit_stmt(s),
            }
            self.out.push_str("    }\n");
        }
        self.out.push_str("    }\n");
    }

    fn emit_assign(&mut self, target: &Expr, value: &str) {
        match &target.kind {
            ExprKind::Ident(name) => {
                let _ = writeln!(self.out, "    {} = {};", sanitize(name), value);
            }
            ExprKind::Field { base, name } => {
                let b = self.emit_expr(base);
                if let Some(idx) = self.field_offset(base, name) {
                    let _ = writeln!(self.out, "    {b}.as.st->fields[{idx}] = {value};");
                } else {
                    let _ = writeln!(
                        self.out,
                        "    {{ RdVal _b = {}; for (int64_t _i = 0; _i < _b.as.st->len; _i++) if (strcmp(_b.as.st->names[_i], \"{}\") == 0) _b.as.st->fields[_i] = {}; }}",
                        b,
                        escape_c(name),
                        value
                    );
                }
            }
            ExprKind::Index { base, index } => {
                let b = self.emit_expr(base);
                let i = self.emit_expr(index);
                let _ = writeln!(
                    self.out,
                    "    if ({b}.tag == RD_LIST) {{ rd_list_set({b}, {i}, {value}); }} else {{ rd_map_set({b}, {i}, {value}); }}"
                );
            }
            _ => {
                let _ = writeln!(self.out, "    rd_abort(\"invalid assignment\");");
            }
        }
    }

    fn emit_short_circuit(&mut self, op: BinaryOp, left: &Expr, right: &Expr) -> String {
        let a = self.emit_expr(left);
        let tmp = self.fresh("sc");
        let label = if op == BinaryOp::And { "&&" } else { "||" };
        let _ = writeln!(self.out, "    RdVal {tmp} = {a};");
        let _ = writeln!(
            self.out,
            "    if ({tmp}.tag != RD_BOOL) rd_abort(\"{label} needs bool\");"
        );
        let saved = std::mem::take(&mut self.out);
        let b = self.emit_expr(right);
        let right_stmts = std::mem::replace(&mut self.out, saved);
        if op == BinaryOp::And {
            let _ = writeln!(self.out, "    if ({tmp}.as.b) {{");
        } else {
            let _ = writeln!(self.out, "    if (!{tmp}.as.b) {{");
        }
        self.out.push_str(&right_stmts);
        let _ = writeln!(self.out, "        {tmp} = {b};");
        self.out.push_str("    }\n");
        tmp
    }

    fn emit_expr(&mut self, expr: &Expr) -> String {
        match &expr.kind {
            ExprKind::Int(v) => format!("rd_i64({v})"),
            ExprKind::Float(v, _) => format!("rd_f64({v:?})"),
            ExprKind::Bool(v) => format!("rd_bool({})", if *v { 1 } else { 0 }),
            ExprKind::Duration { amount, unit } => {
                let ms = duration_ms(*amount, *unit);
                format!("rd_dur({ms})")
            }
            ExprKind::Str(s) => self.emit_string(s),
            ExprKind::Ident(name) => {
                if self.enums.contains_key(name) {
                    format!("rd_enum_new(\"{}\", 0, rd_void())", escape_c(name))
                } else if let Some(native) = self.natives.get(name).copied() {
                    box_native(native, &native_name(name))
                } else {
                    sanitize(name)
                }
            }
            ExprKind::List(items) => {
                let t = self.fresh("list");
                let all_i64 = !items.is_empty()
                    && items
                        .iter()
                        .all(|item| matches!(self.emit_native_peek(item), Some(Native::I64)));
                if all_i64 {
                    let _ = writeln!(self.out, "    RdVal {t} = rd_list_new_i64();");
                    for item in items {
                        let (_, v) = self.emit_native(item).unwrap();
                        let _ = writeln!(self.out, "    rd_list_push_i64({t}, {v});");
                    }
                } else {
                    let _ = writeln!(self.out, "    RdVal {t} = rd_list_new();");
                    for item in items {
                        let v = self.emit_expr(item);
                        let _ = writeln!(self.out, "    rd_list_push({t}, {v});");
                    }
                }
                t
            }
            ExprKind::Map(entries) => {
                let t = self.fresh("map");
                let _ = writeln!(self.out, "    RdVal {t} = rd_map_new();");
                for (k, v) in entries {
                    let kv = self.emit_expr(k);
                    let vv = self.emit_expr(v);
                    let _ = writeln!(self.out, "    rd_map_set({t}, {kv}, {vv});");
                }
                t
            }
            ExprKind::StructLit { name, fields } => {
                let order = self
                    .structs
                    .get(name)
                    .cloned()
                    .unwrap_or_else(|| fields.iter().map(|(n, _)| n.clone()).collect());
                let t = self.fresh("st");
                let _ = writeln!(
                    self.out,
                    "    RdVal {t} = rd_struct_new(\"{}\", {});",
                    escape_c(name),
                    order.len()
                );
                for (i, fname) in order.iter().enumerate() {
                    let value = fields
                        .iter()
                        .find(|(n, _)| n == fname)
                        .map(|(_, e)| e)
                        .expect("type checker ensures fields");
                    let v = self.emit_expr(value);
                    let _ = writeln!(
                        self.out,
                        "    rd_struct_set({t}, {i}, \"{}\", {v});",
                        escape_c(fname)
                    );
                }
                t
            }
            ExprKind::Unary { op, expr } => {
                let v = self.emit_expr(expr);
                match op {
                    UnaryOp::Neg => format!("rd_neg({v})"),
                    UnaryOp::Not => format!("rd_not({v})"),
                }
            }
            ExprKind::Binary { op, left, right } if matches!(op, BinaryOp::And | BinaryOp::Or) => {
                self.emit_short_circuit(*op, left, right)
            }
            ExprKind::Binary { .. } => {
                if let Some((native, cexpr)) = self.emit_native(expr) {
                    return box_native(native, &cexpr);
                }
                self.emit_boxed_infix(expr)
            }
            ExprKind::Field { base, name } => {
                if let ExprKind::Ident(module) = &base.kind {
                    let q = format!("{module}.{name}");
                    if is_builtin_fn(&q) {
                        return q;
                    }
                }
                let b = self.emit_expr(base);
                if let Some(idx) = self.field_offset(base, name) {
                    format!("{b}.as.st->fields[{idx}]")
                } else {
                    format!("rd_struct_get({b}, \"{}\")", escape_c(name))
                }
            }
            ExprKind::Index { base, index } => {
                let b = self.emit_expr(base);
                let i = self.emit_expr(index);
                let t = self.fresh("idx");
                if self.expr_is_i64_list(base) {
                    if let Some((_, iv)) = self.emit_native(index) {
                        let _ = writeln!(
                            self.out,
                            "    RdVal {t} = rd_i64(rd_list_get_i64({b}, {iv}));"
                        );
                    } else {
                        let _ = writeln!(
                            self.out,
                            "    RdVal {t} = rd_i64(rd_list_get_i64({b}, {i}.as.i));"
                        );
                    }
                } else {
                    let _ = writeln!(
                        self.out,
                        "    RdVal {t} = ({b}.tag == RD_MAP) ? rd_map_get({b}, {i}) : rd_list_get({b}, {i});"
                    );
                }
                t
            }
            ExprKind::Try { expr } => {
                let v = self.emit_expr(expr);
                let t = self.fresh("try");
                let _ = writeln!(self.out, "    RdVal {t} = {v};");
                let _ = writeln!(self.out, "    if ({t}.tag == RD_ERR) return {t};");
                let u = self.fresh("ok");
                let _ = writeln!(self.out, "    RdVal {u} = rd_ok_value({t});");
                u
            }
            ExprKind::Call {
                callee,
                type_args,
                args,
            } => self.emit_call_typed(callee, type_args, args),
            ExprKind::Group(inner) => self.emit_expr(inner),
        }
    }

    // Fuse m.set(k, m.get_or(k, default) op rhs) without evaluating a receiver
    // or key twice. Only plain bindings can identify the same map and key.
    fn emit_map_update(&mut self, callee: &Expr, args: &[Arg]) -> Option<String> {
        let ExprKind::Field { base, name } = &callee.kind else {
            return None;
        };
        let [key, value] = args else { return None };
        // A local binding can shadow the runtime helper in generated C.
        if name != "set" || self.locals.contains_key("rd_map_update") {
            return None;
        }
        let ExprKind::Binary { op, left, right } = &value.value.kind else {
            return None;
        };
        // The RHS must not mutate the map between lookup and writeback.
        if matches!(op, BinaryOp::Or | BinaryOp::And)
            || !matches!(
                right.kind,
                ExprKind::Ident(_) | ExprKind::Int(_) | ExprKind::Float(_, _) | ExprKind::Bool(_)
            )
        {
            return None;
        }
        let ExprKind::Call { callee, args, .. } = &left.kind else {
            return None;
        };
        let ExprKind::Field { base: source, name } = &callee.kind else {
            return None;
        };
        let [lookup, default] = args.as_slice() else {
            return None;
        };
        // Qualified builtins such as env.get_or take precedence over methods.
        if name != "get_or"
            || is_builtin_fn(&call_name(callee)?)
            || ident_name(base)? != ident_name(source)?
            || ident_name(&key.value)? != ident_name(&lookup.value)?
        {
            return None;
        }
        let map = self.emit_expr(base);
        let key = self.emit_expr(&key.value);
        let default = self.emit_expr(&default.value);
        let rhs = self.emit_expr(right);
        let f = binary_c(*op);
        Some(format!(
            "rd_map_update({map}, {key}, {default}, {rhs}, {f})"
        ))
    }

    fn emit_call_typed(&mut self, callee: &Expr, type_args: &[Type], args: &[Arg]) -> String {
        if let Some(update) = self.emit_map_update(callee, args) {
            return update;
        }
        let mut argv = Vec::new();
        for a in args {
            argv.push(self.emit_expr(&a.value));
        }
        if call_name(callee).as_deref() == Some("json.parse") {
            let s = argv
                .first()
                .cloned()
                .unwrap_or_else(|| "rd_str_static(\"\", 0)".into());
            if let Some(ty) = type_args.first() {
                let parser = self.ensure_json_parser(ty);
                return format!("{parser}({s})");
            }
            return format!("rd_json_parse({s}, \"any\")");
        }
        if call_name(callee).as_deref() == Some("json.stringify") {
            let v = argv.first().cloned().unwrap_or_else(|| "rd_void()".into());
            return format!("rd_json_stringify({v})");
        }
        if call_name(callee).as_deref() == Some("task.spawn") {
            let f = match args.first().map(|a| &a.value.kind) {
                Some(ExprKind::Ident(n)) => format!("rd_fn_{}", sanitize(n)),
                _ => "NULL".into(),
            };
            let arg = argv.get(1).cloned().unwrap_or_else(|| "rd_void()".into());
            return format!("rd_task_spawn({f}, {arg})");
        }
        if call_name(callee).as_deref() == Some("task.join") {
            let h = argv.first().cloned().unwrap_or_else(|| "rd_void()".into());
            return format!("rd_task_join({h})");
        }
        if call_name(callee).as_deref() == Some("task.map") {
            let xs = argv
                .first()
                .cloned()
                .unwrap_or_else(|| "rd_list_new()".into());
            let f = match args.get(1).map(|a| &a.value.kind) {
                Some(ExprKind::Ident(n)) => format!("rd_fn_{}", sanitize(n)),
                _ => "NULL".into(),
            };
            let workers = argv.get(2).cloned().unwrap_or_else(|| "rd_i64(0)".into());
            return format!("rd_task_map({xs}, {f}, {workers})");
        }
        if let Some(name) = call_name(callee) {
            if name == "Ok" {
                return format!(
                    "rd_ok({})",
                    argv.first().cloned().unwrap_or_else(|| "rd_void()".into())
                );
            }
            if name == "Err" {
                return format!(
                    "rd_err({})",
                    argv.first()
                        .cloned()
                        .unwrap_or_else(|| "rd_error(rd_str_static(\"error\", 5))".into())
                );
            }
            if name == "Error" {
                return format!(
                    "rd_error({})",
                    argv.first()
                        .cloned()
                        .unwrap_or_else(|| "rd_str_static(\"\", 0)".into())
                );
            }
            if let Some(c) = builtin_c(&name) {
                return format!("{c}({})", argv.join(", "));
            }
            if self.enums.contains_key(&name) {
                if argv.len() <= 1 {
                    let payload = argv.first().cloned().unwrap_or_else(|| "rd_void()".into());
                    return format!(
                        "rd_enum_new(\"{}\", {}, {payload})",
                        escape_c(&name),
                        if argv.is_empty() { 0 } else { 1 }
                    );
                }
                let names = args
                    .iter()
                    .map(|a| format!("\"{}\"", escape_c(a.name.as_deref().unwrap_or("payload"))))
                    .collect::<Vec<_>>()
                    .join(", ");
                return format!(
                    "rd_enum_fields(\"{}\", {}, (const char *[]){{{names}}}, (RdVal[]){{{}}})",
                    escape_c(&name),
                    argv.len(),
                    argv.join(", ")
                );
            }
            if self.structs.contains_key(&name) || name.contains('.') && !name.starts_with("rd_") {
                // not a function
            }
            if !name.contains('.') {
                if let Some(sig) = self.fns.get(&name).cloned() {
                    if sig.native_abi {
                        let mut native_args = Vec::new();
                        for (i, a) in args.iter().enumerate() {
                            if let Some(native) = sig.params.get(i).copied().flatten() {
                                if let Some((got, expr)) = self.emit_native(&a.value) {
                                    if got == native {
                                        native_args.push(expr);
                                        continue;
                                    }
                                }
                                let v = self.emit_expr(&a.value);
                                native_args.push(format!("{v}.{}", native_field(native)));
                            } else {
                                native_args.push(self.emit_expr(&a.value));
                            }
                        }
                        let call =
                            format!("rd_impl_{}({})", sanitize(&name), native_args.join(", "));
                        if sig.ret_void {
                            let t = self.fresh("call");
                            let _ = writeln!(self.out, "    {call};");
                            let _ = writeln!(self.out, "    RdVal {t} = rd_void();");
                            return t;
                        }
                        if let Some(ret) = sig.ret_native {
                            return box_native(ret, &call);
                        }
                    }
                }
                return format!("rd_fn_{}({})", sanitize(&name), argv.join(", "));
            }
        }
        if let ExprKind::Field { base, name } = &callee.kind {
            if let Some(module) = ident_name(base) {
                let q = format!("{module}.{name}");
                if let Some(c) = builtin_c(&q) {
                    return format!("{c}({})", argv.join(", "));
                }
            }
            let recv = self.emit_expr(base);
            if name == "sort_by" {
                let f = match args.first().map(|a| &a.value.kind) {
                    Some(ExprKind::Ident(n))
                        if !self.cached_sort_shadowed
                            && self.fns.get(n).is_some_and(|s| s.cache_sort_key) =>
                    {
                        return format!("{CACHED_SORT}({recv}, rd_fn_{})", sanitize(n));
                    }
                    Some(ExprKind::Ident(n)) => format!("rd_fn_{}", sanitize(n)),
                    _ => "NULL".into(),
                };
                return format!("rd_list_sort_by({recv}, {f})");
            }
            if let Some(c) = method_c(name) {
                let mut all = vec![recv];
                all.extend(argv);
                return format!("{c}({})", all.join(", "));
            }
        }
        "rd_void()".into()
    }

    fn emit_string(&mut self, s: &str) -> String {
        let decoded = s.replace('\u{1}', "{").replace('\u{2}', "}");
        if !s.contains('{') {
            return format!(
                "rd_str_static(\"{}\", {})",
                escape_c(&decoded),
                decoded.len()
            );
        }
        let mut parts: Vec<String> = Vec::new();
        let chars: Vec<char> = s.chars().collect();
        let mut i = 0;
        let mut lit = String::new();
        while i < chars.len() {
            if chars[i] == '{' {
                if !lit.is_empty() {
                    parts.push(format!(
                        "rd_str_static(\"{}\", {})",
                        escape_c(&lit),
                        lit.len()
                    ));
                    lit.clear();
                }
                i += 1;
                let mut expr = String::new();
                while i < chars.len() && chars[i] != '}' {
                    expr.push(chars[i]);
                    i += 1;
                }
                parts.push(self.emit_interp(&expr));
            } else if chars[i] == '\u{1}' {
                lit.push('{');
            } else if chars[i] == '\u{2}' {
                lit.push('}');
            } else {
                lit.push(chars[i]);
            }
            i += 1;
        }
        if !lit.is_empty() {
            parts.push(format!(
                "rd_str_static(\"{}\", {})",
                escape_c(&lit),
                lit.len()
            ));
        }
        if parts.is_empty() {
            return "rd_str_static(\"\", 0)".into();
        }
        let mut acc = parts[0].clone();
        for p in parts.iter().skip(1) {
            acc = format!("rd_str_append({acc}, {p})");
        }
        acc
    }

    fn append_interp_part(&mut self, dest: &str, part: &Expr) -> bool {
        let text = match &part.kind {
            ExprKind::Str(text) if text.contains('{') => text.clone(),
            ExprKind::Ident(name) => match self.interp_lets.get(name) {
                Some(text) => text.clone(),
                None => return false,
            },
            _ => return false,
        };
        self.emit_append_interp(dest, &text);
        true
    }

    fn emit_append_interp(&mut self, dest: &str, s: &str) {
        let chars: Vec<char> = s.chars().collect();
        let mut i = 0;
        let mut lit = String::new();
        let dst = sanitize(dest);
        while i < chars.len() {
            if chars[i] == '{' {
                if !lit.is_empty() {
                    let decoded = lit.replace('\u{1}', "{").replace('\u{2}', "}");
                    let _ = writeln!(
                        self.out,
                        "    {dst} = rd_str_append_bytes({dst}, \"{}\", {});",
                        escape_c(&decoded),
                        decoded.len()
                    );
                    lit.clear();
                }
                i += 1;
                let mut expr = String::new();
                while i < chars.len() && chars[i] != '}' {
                    expr.push(chars[i]);
                    i += 1;
                }
                let lexed = crate::lexer::lex("interp", &expr);
                let parsed = crate::parser::parse_expression("interp", lexed.tokens);
                if let Some(parsed_expr) = parsed.expr {
                    if let Some((Native::I64, n)) = self.emit_native(&parsed_expr) {
                        let _ = writeln!(self.out, "    {dst} = rd_str_append_i64({dst}, {n});");
                    } else {
                        let piece = self.emit_interp(&expr);
                        let _ = writeln!(self.out, "    {dst} = rd_str_append({dst}, {piece});");
                    }
                }
            } else if chars[i] == '\u{1}' {
                lit.push('{');
            } else if chars[i] == '\u{2}' {
                lit.push('}');
            } else {
                lit.push(chars[i]);
            }
            i += 1;
        }
        if !lit.is_empty() {
            let decoded = lit.replace('\u{1}', "{").replace('\u{2}', "}");
            let _ = writeln!(
                self.out,
                "    {dst} = rd_str_append_bytes({dst}, \"{}\", {});",
                escape_c(&decoded),
                decoded.len()
            );
        }
    }

    fn emit_interp(&mut self, expr: &str) -> String {
        let lexed = crate::lexer::lex("interp", expr);
        let parsed = crate::parser::parse_expression("interp", lexed.tokens);
        if let Some(parsed_expr) = parsed.expr {
            let v = self.emit_expr(&parsed_expr);
            format!("rd_str_of({v})")
        } else {
            "rd_str_static(\"\", 0)".into()
        }
    }

    fn ensure_json_parser(&mut self, ty: &Type) -> String {
        let key = self.type_desc(ty);
        if let Some(id) = self.json_ids.get(&key) {
            return format!("rd_jp_{id}");
        }
        let id = self.json_ids.len() as u32;
        self.json_ids.insert(key.clone(), id);
        let _ = writeln!(self.json_protos, "static RdVal rd_jp_{id}(RdVal s);");
        let _ = writeln!(self.json_protos, "static RdVal rd_jpi_{id}(RdJson *j);");
        let inner = self.emit_json_inner(ty);
        let _ = writeln!(
            self.json_defs,
            "static RdVal rd_jpi_{id}(RdJson *j) {{\n{inner}}}\n"
        );
        let _ = writeln!(
            self.json_defs,
            "static RdVal rd_jp_{id}(RdVal s) {{\n    RdJson j;\n    rd_json_init(&j, s);\n    RdVal v = rd_jpi_{id}(&j);\n    if (j.err) return rd_json_finish(&j, v);\n    return rd_json_finish(&j, v);\n}}\n"
        );
        format!("rd_jp_{id}")
    }

    fn emit_json_inner(&mut self, ty: &Type) -> String {
        match &ty.kind {
            TypeKind::Result(inner) => self.emit_json_inner(inner),
            TypeKind::List(inner) => {
                let elem = self.json_read_expr(inner);
                format!(
                    "    if (!rd_json_take(j, '[')) {{ rd_json_fail(j, \"array\"); return rd_void(); }}\n    RdVal list = rd_list_new();\n    rd_json_ws(j);\n    if (*j->p == ']') {{ j->p++; return list; }}\n    int64_t _ji = 0;\n    for (;;) {{\n        rd_json_path_index(j, _ji);\n        RdVal item = {elem};\n        rd_json_path_pop(j);\n        if (j->err) return rd_void();\n        rd_list_push(list, item);\n        _ji++;\n        rd_json_ws(j);\n        if (*j->p == ',') {{ j->p++; continue; }}\n        if (*j->p == ']') {{ j->p++; return list; }}\n        j->err = \"expected `,` or `]` in JSON array\";\n        return rd_void();\n    }}\n"
                )
            }
            TypeKind::Map { value, .. } => {
                let elem = self.json_read_expr(value);
                format!(
                    "    if (!rd_json_take(j, '{{')) {{ rd_json_fail(j, \"object\"); return rd_void(); }}\n    RdVal map = rd_map_new();\n    rd_json_ws(j);\n    if (*j->p != '}}') {{\n        for (;;) {{\n            RdVal key = rd_json_read_str(j);\n            if (j->err) return rd_void();\n            if (!rd_json_take(j, ':')) {{ j->err = \"expected `:` in JSON object\"; return rd_void(); }}\n            rd_json_path_field(j, key.as.s.ptr, key.as.s.len);\n            RdVal val = {elem};\n            rd_json_path_pop(j);\n            if (j->err) return rd_void();\n            rd_map_set(map, key, val);\n            rd_json_ws(j);\n            if (*j->p == ',') {{ j->p++; continue; }}\n            break;\n        }}\n    }}\n    if (!rd_json_take(j, '}}')) {{ j->err = \"expected `}}` in JSON object\"; return rd_void(); }}\n    return map;\n"
                )
            }
            TypeKind::Named { name, .. } => {
                if name == "i64" {
                    return "    return rd_json_read_i64(j);\n".into();
                }
                if name == "f64" {
                    return "    return rd_json_read_f64(j);\n".into();
                }
                if name == "bool" {
                    return "    return rd_json_read_bool(j);\n".into();
                }
                if name == "str" {
                    return "    return rd_json_read_str(j);\n".into();
                }
                if let Some(fields) = self.field_tys.get(name).cloned() {
                    return self.emit_json_struct(name, &fields);
                }
                let desc = self.type_desc(ty);
                format!(
                    "    return rd_json_read_desc(j, \"{}\");\n",
                    escape_c(&desc)
                )
            }
        }
    }

    fn json_read_expr(&mut self, ty: &Type) -> String {
        match &ty.kind {
            TypeKind::Named { name, .. } if name == "i64" => "rd_json_read_i64(j)".into(),
            TypeKind::Named { name, .. } if name == "f64" => "rd_json_read_f64(j)".into(),
            TypeKind::Named { name, .. } if name == "bool" => "rd_json_read_bool(j)".into(),
            TypeKind::Named { name, .. } if name == "str" => "rd_json_read_str(j)".into(),
            TypeKind::Result(inner) => self.json_read_expr(inner),
            _ => {
                let parser = self.ensure_json_parser(ty);
                format!("rd_jpi_{}(j)", parser.trim_start_matches("rd_jp_"))
            }
        }
    }

    fn emit_json_struct(&mut self, name: &str, fields: &[(String, Type)]) -> String {
        let mut out = String::new();
        let _ = writeln!(
            out,
            "    if (!rd_json_take(j, '{{')) {{ rd_json_fail(j, \"object\"); return rd_void(); }}"
        );
        let _ = writeln!(
            out,
            "    RdVal st = rd_struct_new(\"{}\", {});",
            escape_c(name),
            fields.len()
        );
        for (i, (fname, _)) in fields.iter().enumerate() {
            let _ = writeln!(
                out,
                "    rd_struct_set(st, {i}, \"{}\", rd_void());",
                escape_c(fname)
            );
            let _ = writeln!(out, "    int seen_{i} = 0;");
        }
        out.push_str("    rd_json_ws(j);\n");
        out.push_str("    if (*j->p != '}') {\n");
        out.push_str("        for (;;) {\n");
        out.push_str("            const char *k = NULL; int64_t kn = 0;\n");
        out.push_str("            if (!rd_json_read_key(j, &k, &kn)) return rd_void();\n");
        out.push_str(
            "            if (!rd_json_take(j, ':')) { j->err = \"expected `:` in JSON object\"; return rd_void(); }\n",
        );
        for (i, (fname, fty)) in fields.iter().enumerate() {
            let read = self.json_read_expr(fty);
            let _ = writeln!(
                out,
                "            {} (kn == {} && memcmp(k, \"{}\", {}) == 0) {{",
                if i == 0 { "if" } else { "else if" },
                fname.len(),
                escape_c(fname),
                fname.len()
            );
            let _ = writeln!(
                out,
                "                rd_json_path_field(j, \"{}\", {});",
                escape_c(fname),
                fname.len()
            );
            let _ = writeln!(out, "                RdVal fv = {read};");
            out.push_str("                rd_json_path_pop(j);\n");
            out.push_str("                if (j->err) return rd_void();\n");
            out.push_str(
                "                if (fv.tag == RD_NULL) { rd_json_fail_got(j, \"value\", \"null\"); return rd_void(); }\n",
            );
            let _ = writeln!(
                out,
                "                rd_struct_set(st, {i}, \"{}\", fv);",
                escape_c(fname)
            );
            let _ = writeln!(out, "                seen_{i} = 1;");
            out.push_str("            }\n");
        }
        if fields.is_empty() {
            out.push_str("            rd_json_skip_value(j);\n");
        } else {
            out.push_str("            else {\n");
            out.push_str("                rd_json_skip_value(j);\n");
            out.push_str("                if (j->err) return rd_void();\n");
            out.push_str("            }\n");
        }
        out.push_str("            rd_json_ws(j);\n");
        out.push_str("            if (*j->p == ',') { j->p++; continue; }\n");
        out.push_str("            break;\n");
        out.push_str("        }\n");
        out.push_str("    }\n");
        out.push_str(
            "    if (!rd_json_take(j, '}')) { j->err = \"expected `}` in JSON object\"; return rd_void(); }\n",
        );
        for (i, (fname, _)) in fields.iter().enumerate() {
            let _ = writeln!(
                out,
                "    if (!seen_{i}) {{ rd_json_fail_missing(j, \"{}\", {}); return rd_void(); }}",
                escape_c(fname),
                fname.len()
            );
        }
        out.push_str("    return st;\n");
        out
    }

    fn type_desc(&self, ty: &Type) -> String {
        match &ty.kind {
            TypeKind::List(inner) => format!("[{}]", self.type_desc(inner)),
            TypeKind::Map { value, .. } => format!("{{str:{}}}", self.type_desc(value)),
            TypeKind::Result(inner) => self.type_desc(inner),
            TypeKind::Named { name, .. } => {
                if let Some(fields) = self.field_tys.get(name).cloned() {
                    let body = fields
                        .iter()
                        .map(|(n, t)| format!("{n}={}", self.type_desc(t)))
                        .collect::<Vec<_>>()
                        .join(";");
                    format!("struct:{name}:({body})")
                } else if name == "http.Response" {
                    "struct:http.Response:(status=i64;body=str;ok=bool)".into()
                } else if name == "fs.Entry" {
                    "struct:fs.Entry:(path=str;is_file=bool;is_dir=bool;size=i64)".into()
                } else if name == "proc.Output" {
                    "struct:proc.Output:(stdout=str;stderr=str;status=i64)".into()
                } else {
                    name.clone()
                }
            }
        }
    }

    fn emit_native(&mut self, expr: &Expr) -> Option<(Native, String)> {
        match &expr.kind {
            ExprKind::Int(v) => Some((Native::I64, format!("{v}"))),
            ExprKind::Float(v, _) => Some((Native::F64, format!("{v:?}"))),
            ExprKind::Bool(v) => Some((Native::Bool, if *v { "1".into() } else { "0".into() })),
            ExprKind::Ident(name) => self
                .natives
                .get(name)
                .copied()
                .map(|native| (native, native_name(name))),
            ExprKind::Field { base, name } => {
                let idx = self.field_offset(base, name)?;
                let fty = self.field_type(base, name)?;
                let native = native_of(&fty)?;
                let b = self.emit_expr(base);
                Some((
                    native,
                    format!("{b}.as.st->fields[{idx}].{}", native_field(native)),
                ))
            }
            ExprKind::Call {
                callee,
                args,
                type_args: _,
            } => {
                let name = call_name(callee)?;
                let sig = self.fns.get(&name)?.clone();
                if !sig.native_abi {
                    return None;
                }
                let ret = sig.ret_native?;
                let mut native_args = Vec::new();
                for (i, a) in args.iter().enumerate() {
                    let want = sig.params.get(i).copied().flatten()?;
                    if let Some((got, expr)) = self.emit_native(&a.value) {
                        if got == want {
                            native_args.push(expr);
                            continue;
                        }
                    }
                    return None;
                }
                Some((
                    ret,
                    format!("rd_impl_{}({})", sanitize(&name), native_args.join(", ")),
                ))
            }
            ExprKind::Group(inner) => self.emit_native(inner),
            ExprKind::Unary { op, expr } => {
                let (native, v) = self.emit_native(expr)?;
                match (op, native) {
                    (UnaryOp::Neg, Native::I64) => {
                        let t = self.fresh("n");
                        let _ = writeln!(self.out, "    int64_t {t} = -({v});");
                        Some((Native::I64, t))
                    }
                    (UnaryOp::Neg, Native::F64) => Some((Native::F64, format!("(-({v}))"))),
                    (UnaryOp::Not, Native::Bool) => Some((Native::Bool, format!("(!({v}))"))),
                    _ => None,
                }
            }
            ExprKind::Binary { op, .. } if !matches!(op, BinaryOp::And | BinaryOp::Or) => {
                self.emit_native_infix(expr)
            }
            _ => None,
        }
    }

    fn emit_native_infix(&mut self, expr: &Expr) -> Option<(Native, String)> {
        let mut stack = Vec::new();
        let mut current = expr;
        loop {
            match &current.kind {
                ExprKind::Group(inner) => current = inner,
                ExprKind::Binary { op, left, right }
                    if !matches!(op, BinaryOp::And | BinaryOp::Or) =>
                {
                    stack.push((*op, right.as_ref()));
                    current = left;
                }
                _ => break,
            }
        }
        let (mut native, mut acc) = self.emit_native(current)?;
        while let Some((op, right)) = stack.pop() {
            let (rn, rv) = self.emit_native(right)?;
            if rn != native {
                return None;
            }
            let (next_native, next) = self.emit_native_op(op, native, &acc, &rv)?;
            native = next_native;
            acc = next;
        }
        Some((native, acc))
    }

    fn emit_boxed_infix(&mut self, expr: &Expr) -> String {
        let mut stack = Vec::new();
        let mut current = expr;
        loop {
            match &current.kind {
                ExprKind::Group(inner) => current = inner,
                ExprKind::Binary { op, left, right }
                    if !matches!(op, BinaryOp::And | BinaryOp::Or) =>
                {
                    stack.push((*op, right.as_ref()));
                    current = left;
                }
                _ => break,
            }
        }
        let mut acc = self.emit_expr(current);
        while let Some((op, right)) = stack.pop() {
            let b = self.emit_expr(right);
            acc = format!("{}({acc}, {b})", binary_c(op));
        }
        acc
    }

    fn emit_native_op(
        &mut self,
        op: BinaryOp,
        native: Native,
        lv: &str,
        rv: &str,
    ) -> Option<(Native, String)> {
        match (op, native) {
            (BinaryOp::Add, Native::I64)
            | (BinaryOp::Sub, Native::I64)
            | (BinaryOp::Mul, Native::I64) => {
                let t = self.fresh("n");
                let builtin = match op {
                    BinaryOp::Add => "__builtin_add_overflow",
                    BinaryOp::Sub => "__builtin_sub_overflow",
                    _ => "__builtin_mul_overflow",
                };
                let _ = writeln!(self.out, "    int64_t {t};");
                let _ = writeln!(
                    self.out,
                    "    if ({builtin}({lv}, {rv}, &{t})) rd_abort(\"integer overflow\");"
                );
                Some((Native::I64, t))
            }
            (BinaryOp::Div, Native::I64) | (BinaryOp::Rem, Native::I64) => {
                let t = self.fresh("n");
                let _ = writeln!(
                    self.out,
                    "    if (({rv}) == 0) rd_abort(\"division by zero\");"
                );
                let op_s = if op == BinaryOp::Div { "/" } else { "%" };
                let _ = writeln!(self.out, "    int64_t {t} = ({lv}) {op_s} ({rv});");
                Some((Native::I64, t))
            }
            (BinaryOp::Add, Native::F64) => Some((Native::F64, format!("(({lv}) + ({rv}))"))),
            (BinaryOp::Sub, Native::F64) => Some((Native::F64, format!("(({lv}) - ({rv}))"))),
            (BinaryOp::Mul, Native::F64) => Some((Native::F64, format!("(({lv}) * ({rv}))"))),
            (BinaryOp::Div, Native::F64) => Some((Native::F64, format!("(({lv}) / ({rv}))"))),
            (BinaryOp::Eq, _) => Some((Native::Bool, format!("{lv} == {rv}"))),
            (BinaryOp::Ne, _) => Some((Native::Bool, format!("{lv} != {rv}"))),
            (BinaryOp::Lt, _) => Some((Native::Bool, format!("{lv} < {rv}"))),
            (BinaryOp::Le, _) => Some((Native::Bool, format!("{lv} <= {rv}"))),
            (BinaryOp::Gt, _) => Some((Native::Bool, format!("{lv} > {rv}"))),
            (BinaryOp::Ge, _) => Some((Native::Bool, format!("{lv} >= {rv}"))),
            _ => None,
        }
    }

    fn stream_for(&self, expr: &Expr) -> Option<StreamSrc> {
        if let Some(src) = stream_src(expr) {
            return Some(src);
        }
        if let ExprKind::Ident(name) = &expr.kind {
            return self.stream_lets.get(name).cloned();
        }
        None
    }

    fn emit_stream_for(
        &mut self,
        name: &str,
        ty: &Type,
        src: &StreamSrc,
        filter: Option<&Expr>,
        body: &Block,
    ) {
        let text = self.emit_expr(&src.text);
        let sep = if src.lines {
            "rd_str_static(\"\\n\", 1)".to_string()
        } else if let Some(sep) = &src.sep {
            self.emit_expr(sep)
        } else {
            "rd_str_static(\"\", 0)".to_string()
        };
        let source = self.fresh("src");
        let needle = self.fresh("sep");
        let start = self.fresh("start");
        let i = self.fresh("i");
        let at_end = self.fresh("at_end");
        let hit = self.fresh("hit");
        let _ = writeln!(self.out, "    RdStr {source} = rd_as_str({text});");
        let _ = writeln!(self.out, "    RdStr {needle} = rd_as_str({sep});");
        let _ = writeln!(self.out, "    int64_t {start} = 0;");
        let _ = writeln!(
            self.out,
            "    for (int64_t {i} = 0; {i} <= {source}.len; ) {{"
        );
        // Jump to the next separator instead of probing every byte with memcmp.
        // One-byte needles, including lines(), use memchr. An empty needle still
        // yields the whole remaining string as a single part.
        let _ = writeln!(self.out, "        if ({i} < {source}.len) {{");
        let _ = writeln!(self.out, "            if ({needle}.len == 1) {{");
        let _ = writeln!(
            self.out,
            "                const char *{hit} = (const char *)memchr({source}.ptr + {i}, (unsigned char){needle}.ptr[0], (size_t)({source}.len - {i}));"
        );
        let _ = writeln!(
            self.out,
            "                {i} = {hit} ? (int64_t)({hit} - {source}.ptr) : {source}.len;"
        );
        let _ = writeln!(self.out, "            }} else if ({needle}.len > 1) {{");
        let _ = writeln!(
            self.out,
            "                while ({i} + {needle}.len <= {source}.len && memcmp({source}.ptr + {i}, {needle}.ptr, (size_t){needle}.len) != 0) {i}++;"
        );
        let _ = writeln!(
            self.out,
            "                if ({i} + {needle}.len > {source}.len) {i} = {source}.len;"
        );
        let _ = writeln!(self.out, "            }} else {{");
        let _ = writeln!(self.out, "                {i} = {source}.len;");
        let _ = writeln!(self.out, "            }}");
        let _ = writeln!(self.out, "        }}");
        let _ = writeln!(self.out, "        int {at_end} = {i} == {source}.len;");
        if src.lines {
            let _ = writeln!(
                self.out,
                "        if ({at_end} && {start} == {source}.len && {source}.len > 0 && {source}.ptr[{source}.len - 1] == '\\n') break;"
            );
            let _ = writeln!(
                self.out,
                "        if ({at_end} && {source}.len == 0) break;"
            );
        }
        let _ = writeln!(self.out, "        RdVal {};", sanitize(name));
        let _ = writeln!(self.out, "        {}.tag = RD_STR;", sanitize(name));
        let _ = writeln!(
            self.out,
            "        {}.as.s.ptr = {source}.ptr + {start};",
            sanitize(name)
        );
        let _ = writeln!(
            self.out,
            "        {}.as.s.len = {i} - {start};",
            sanitize(name)
        );
        // Streamed substrings borrow the source buffer; they own no capacity.
        let _ = writeln!(self.out, "        {}.as.s.cap = 0;", sanitize(name));
        self.locals.insert(name.to_string(), ty.clone());
        if let Some(filter) = filter {
            let c = self.emit_expr(filter);
            let _ = writeln!(self.out, "        if (!{c}.as.b) {{");
            let _ = writeln!(self.out, "            if ({at_end}) break;");
            let _ = writeln!(
                self.out,
                "            {i} += {needle}.len > 0 ? {needle}.len : 1; {start} = {i}; continue;"
            );
            let _ = writeln!(self.out, "        }}");
        }
        self.loops.push(LoopKind::Stream {
            at_end: at_end.clone(),
            i: i.clone(),
            start: start.clone(),
            needle: needle.clone(),
        });
        self.emit_block(body);
        self.loops.pop();
        self.locals.remove(name);
        let _ = writeln!(self.out, "        if ({at_end}) break;");
        let _ = writeln!(
            self.out,
            "        {i} += {needle}.len > 0 ? {needle}.len : 1; {start} = {i};"
        );
        let _ = writeln!(self.out, "    }}");
    }

    fn emit_continue(&mut self) {
        let stream = match self.loops.last() {
            Some(LoopKind::Stream {
                at_end,
                i,
                start,
                needle,
            }) => Some((at_end.clone(), i.clone(), start.clone(), needle.clone())),
            _ => None,
        };
        if let Some((at_end, i, start, needle)) = stream {
            let _ = writeln!(self.out, "        if ({at_end}) break;");
            let _ = writeln!(
                self.out,
                "        {i} += {needle}.len > 0 ? {needle}.len : 1; {start} = {i}; continue;"
            );
        } else {
            self.out.push_str("    continue;\n");
        }
    }

    fn emit_native_peek(&self, expr: &Expr) -> Option<Native> {
        match &expr.kind {
            ExprKind::Int(_) => Some(Native::I64),
            ExprKind::Float(_, _) => Some(Native::F64),
            ExprKind::Bool(_) => Some(Native::Bool),
            ExprKind::Ident(name) => self.natives.get(name).copied(),
            ExprKind::Group(inner) => self.emit_native_peek(inner),
            _ => None,
        }
    }

    fn expr_is_i64_list(&self, expr: &Expr) -> bool {
        match &expr.kind {
            ExprKind::Ident(name) => self.locals.get(name).is_some_and(is_i64_list),
            ExprKind::Group(inner) => self.expr_is_i64_list(inner),
            _ => false,
        }
    }

    fn field_offset(&self, base: &Expr, name: &str) -> Option<usize> {
        let ty = self.expr_struct_name(base)?;
        self.structs
            .get(&ty)?
            .iter()
            .position(|field| field == name)
    }

    fn field_type(&self, base: &Expr, name: &str) -> Option<Type> {
        let ty = self.expr_struct_name(base)?;
        self.field_tys
            .get(&ty)?
            .iter()
            .find(|(field, _)| field == name)
            .map(|(_, t)| t.clone())
    }

    fn expr_struct_name(&self, expr: &Expr) -> Option<String> {
        match &expr.kind {
            ExprKind::Ident(name) => match self.locals.get(name).map(|t| &t.kind) {
                Some(TypeKind::Named { name, .. }) if self.structs.contains_key(name) => {
                    Some(name.clone())
                }
                _ => None,
            },
            ExprKind::Field { base, name } => {
                let parent = self.expr_struct_name(base)?;
                self.field_tys.get(&parent)?.iter().find_map(|(field, ty)| {
                    if field == name {
                        match &ty.kind {
                            TypeKind::Named { name, .. } if self.structs.contains_key(name) => {
                                Some(name.clone())
                            }
                            _ => None,
                        }
                    } else {
                        None
                    }
                })
            }
            ExprKind::Group(inner) => self.expr_struct_name(inner),
            _ => None,
        }
    }

    fn emitting_native_ret(&self) -> bool {
        self.current_native_abi
            && self
                .current_ret
                .as_ref()
                .is_some_and(|ty| native_of(ty).is_some() && !is_result_type(ty))
    }

    fn emitting_native_void(&self) -> bool {
        self.current_native_abi
            && self.current_ret.as_ref().is_some_and(returns_voidish)
            && !self.current_ret.as_ref().is_some_and(is_result_type)
    }

    fn fresh(&mut self, prefix: &str) -> String {
        self.tmp += 1;
        format!("_{prefix}{}", self.tmp)
    }
}

fn native_ret_c(sig: &FnSig) -> &'static str {
    if sig.ret_void {
        "void"
    } else {
        native_c_type(sig.ret_native.unwrap_or(Native::I64))
    }
}

fn native_params_decl(f: &FnDecl) -> String {
    if f.params.is_empty() {
        "void".into()
    } else {
        f.params
            .iter()
            .map(|p| {
                let ty = native_of(&p.ty).map(native_c_type).unwrap_or("RdVal");
                format!("{ty} {}", sanitize(&p.name))
            })
            .collect::<Vec<_>>()
            .join(", ")
    }
}

fn params_decl(f: &FnDecl) -> String {
    if f.params.is_empty() {
        "void".into()
    } else {
        f.params
            .iter()
            .map(|p| format!("RdVal {}", sanitize(&p.name)))
            .collect::<Vec<_>>()
            .join(", ")
    }
}

fn is_result_type(ty: &Type) -> bool {
    matches!(ty.kind, TypeKind::Result(_))
}

fn returns_voidish(ty: &Type) -> bool {
    match &ty.kind {
        TypeKind::Named { name, .. } => name == "void",
        TypeKind::Result(inner) => returns_voidish(inner),
        _ => false,
    }
}

fn sanitize(name: &str) -> String {
    name.replace('.', "_")
}

fn escape_c(s: &str) -> String {
    escape_c_bytes(s.as_bytes(), true)
}

/// Escape a filesystem path for a C string literal. Brace-marker bytes stay bytes.
pub(crate) fn escape_c_path(path: &str) -> String {
    escape_c_bytes(path.as_bytes(), false)
}

fn escape_c_bytes(bytes: &[u8], brace_markers: bool) -> String {
    let mut out = String::with_capacity(bytes.len());
    let mut after_hex = false;
    for &b in bytes {
        // A hex escape consumes every following hex digit, so split the literal
        // before a raw digit: "\x00" "b" rather than "\x00b".
        if after_hex && b.is_ascii_hexdigit() {
            out.push_str("\" \"");
        }
        after_hex = false;
        match b {
            b'\\' => out.push_str("\\\\"),
            b'"' => out.push_str("\\\""),
            b'\n' => out.push_str("\\n"),
            b'\t' => out.push_str("\\t"),
            b'\r' => out.push_str("\\r"),
            b'?' => out.push_str("\\?"),
            0x01 if brace_markers => out.push('{'),
            0x02 if brace_markers => out.push('}'),
            0x20..=0x7e => out.push(b as char),
            _ => {
                let _ = write!(out, "\\x{b:02x}");
                after_hex = true;
            }
        }
    }
    out
}

fn duration_ms(amount: i64, unit: DurationUnit) -> i64 {
    unit.millis(amount).unwrap_or(0)
}

fn flatten_add<'a>(expr: &'a Expr, out: &mut Vec<&'a Expr>) {
    let mut stack = vec![expr];
    while let Some(expr) = stack.pop() {
        match &expr.kind {
            ExprKind::Group(inner) => stack.push(inner),
            ExprKind::Binary {
                op: BinaryOp::Add,
                left,
                right,
            } => {
                stack.push(right);
                stack.push(left);
            }
            _ => out.push(expr),
        }
    }
}

fn is_i64_list(ty: &Type) -> bool {
    matches!(&ty.kind, TypeKind::List(inner) if native_of(inner) == Some(Native::I64))
}

fn is_str_list(ty: &Type) -> bool {
    matches!(&ty.kind, TypeKind::List(inner) if matches!(&inner.kind, TypeKind::Named { name, .. } if name == "str"))
}

fn stream_src(expr: &Expr) -> Option<StreamSrc> {
    let ExprKind::Call { callee, args, .. } = &expr.kind else {
        return None;
    };
    let ExprKind::Field { base, name } = &callee.kind else {
        return None;
    };
    if name == "lines" && args.is_empty() {
        return Some(StreamSrc {
            text: (**base).clone(),
            sep: None,
            lines: true,
        });
    }
    if name == "split" && args.len() == 1 {
        return Some(StreamSrc {
            text: (**base).clone(),
            sep: Some(args[0].value.clone()),
            lines: false,
        });
    }
    None
}

fn interp_only_lets(block: &Block) -> HashMap<String, bool> {
    let mut lets = HashMap::new();
    let mut other_uses = ValueUses::default();
    collect_interp_lets(block, &mut lets, &mut other_uses);
    lets.into_keys()
        .map(|name| {
            let used = other_uses.other.contains(&name) || other_uses.indexed.contains(&name);
            (name, !used)
        })
        .collect()
}

fn collect_interp_lets(block: &Block, lets: &mut HashMap<String, ()>, other_uses: &mut ValueUses) {
    for stmt in &block.stmts {
        match stmt {
            Stmt::Let { name, value, .. } => {
                if matches!(&value.kind, ExprKind::Str(text) if text.contains('{')) {
                    lets.insert(name.clone(), ());
                }
                count_value_uses(value, other_uses);
            }
            Stmt::Assign { target, value, .. } => {
                if let ExprKind::Ident(name) = &target.kind {
                    let mut parts = Vec::new();
                    flatten_add(value, &mut parts);
                    if parts.len() >= 2 && matches!(&parts[0].kind, ExprKind::Ident(n) if n == name)
                    {
                        for part in parts.iter().skip(1) {
                            if let ExprKind::Ident(used) = &part.kind {
                                // Appending this interpolated local does not count as another use.
                                let _ = used;
                            } else {
                                count_value_uses(part, other_uses);
                            }
                        }
                        continue;
                    }
                }
                count_value_uses(target, other_uses);
                count_value_uses(value, other_uses);
            }
            Stmt::If { .. } => {
                let mut current = stmt;
                loop {
                    let Stmt::If {
                        cond,
                        then_block,
                        else_branch,
                        ..
                    } = current
                    else {
                        collect_interp_lets(
                            &Block {
                                stmts: vec![current.clone()],
                                span: stmt_span(current),
                            },
                            lets,
                            other_uses,
                        );
                        break;
                    };
                    count_value_uses(cond, other_uses);
                    collect_interp_lets(then_block, lets, other_uses);
                    match else_branch {
                        Some(ElseBranch::Else(block)) => {
                            collect_interp_lets(block, lets, other_uses);
                            break;
                        }
                        Some(ElseBranch::ElseIf(next)) => current = next,
                        None => break,
                    }
                }
            }
            Stmt::While { cond, body, .. } => {
                count_value_uses(cond, other_uses);
                collect_interp_lets(body, lets, other_uses);
            }
            Stmt::For {
                iter, filter, body, ..
            } => {
                if let ForIter::Expr(expr) = iter {
                    count_value_uses(expr, other_uses);
                } else if let ForIter::Range { start, end, .. } = iter {
                    count_value_uses(start, other_uses);
                    count_value_uses(end, other_uses);
                }
                if let Some(filter) = filter {
                    count_value_uses(filter, other_uses);
                }
                collect_interp_lets(body, lets, other_uses);
            }
            Stmt::Match {
                scrutinee, arms, ..
            } => {
                count_value_uses(scrutinee, other_uses);
                for arm in arms {
                    match &arm.body {
                        ArmBody::Expr(expr) => count_value_uses(expr, other_uses),
                        ArmBody::Block(block) => collect_interp_lets(block, lets, other_uses),
                        ArmBody::Stmt(stmt) => collect_interp_lets(
                            &Block {
                                stmts: vec![(**stmt).clone()],
                                span: stmt_span(stmt),
                            },
                            lets,
                            other_uses,
                        ),
                    }
                }
            }
            Stmt::Return { value, .. } => {
                if let Some(value) = value {
                    count_value_uses(value, other_uses);
                }
            }
            Stmt::Expr { expr, .. } => count_value_uses(expr, other_uses),
            Stmt::Break { .. } | Stmt::Continue { .. } => {}
        }
    }
}

fn stmt_span(stmt: &Stmt) -> crate::span::Span {
    match stmt {
        Stmt::Let { span, .. }
        | Stmt::Assign { span, .. }
        | Stmt::Return { span, .. }
        | Stmt::Break { span }
        | Stmt::Continue { span }
        | Stmt::If { span, .. }
        | Stmt::While { span, .. }
        | Stmt::For { span, .. }
        | Stmt::Match { span, .. }
        | Stmt::Expr { span, .. } => *span,
    }
}

enum StreamUse {
    Iterate,
    Indexed,
}

#[derive(Default)]
struct ValueUses {
    indexed: HashSet<String>,
    other: HashSet<String>,
    interpolated: HashSet<String>,
}

fn stream_uses(block: &Block) -> HashMap<String, StreamUse> {
    let mut lets = HashMap::new();
    let mut uses = ValueUses::default();
    collect_stream_lets(block, &mut lets, &mut uses);
    lets.into_keys()
        .filter_map(|name| {
            if uses.other.contains(&name) {
                return None;
            }
            if !uses.indexed.contains(&name) {
                return Some((name, StreamUse::Iterate));
            }
            // Interpolations are parsed separately. A hidden call could
            // retain the list, so conservatively keep those in the arena.
            if uses.interpolated.contains(&name) {
                return None;
            }
            Some((name, StreamUse::Indexed))
        })
        .collect()
}

fn collect_stream_lets(block: &Block, lets: &mut HashMap<String, ()>, value_uses: &mut ValueUses) {
    for stmt in &block.stmts {
        match stmt {
            Stmt::Let { name, value, .. } => {
                if stream_src(value).is_some() {
                    lets.insert(name.clone(), ());
                }
                count_value_uses(value, value_uses);
            }
            Stmt::Assign { target, value, .. } => {
                if let ExprKind::Index { base, index } = &target.kind {
                    // An indexed write is not a read-only use.
                    count_value_uses(base, value_uses);
                    count_value_uses(index, value_uses);
                } else {
                    count_value_uses(target, value_uses);
                }
                count_value_uses(value, value_uses);
            }
            Stmt::Return { value, .. } => {
                if let Some(value) = value {
                    count_value_uses(value, value_uses);
                }
            }
            Stmt::If { .. } => {
                let mut current = stmt;
                loop {
                    let Stmt::If {
                        cond,
                        then_block,
                        else_branch,
                        ..
                    } = current
                    else {
                        collect_stream_lets(
                            &Block {
                                stmts: vec![current.clone()],
                                span: stmt_span(current),
                            },
                            lets,
                            value_uses,
                        );
                        break;
                    };
                    count_value_uses(cond, value_uses);
                    collect_stream_lets(then_block, lets, value_uses);
                    match else_branch {
                        Some(ElseBranch::Else(block)) => {
                            collect_stream_lets(block, lets, value_uses);
                            break;
                        }
                        Some(ElseBranch::ElseIf(next)) => current = next,
                        None => break,
                    }
                }
            }
            Stmt::While { cond, body, .. } => {
                count_value_uses(cond, value_uses);
                collect_stream_lets(body, lets, value_uses);
            }
            Stmt::For {
                iter, filter, body, ..
            } => {
                if let ForIter::Expr(expr) = iter {
                    if let ExprKind::Ident(name) = &expr.kind {
                        // Iteration does not count as a value use.
                        let _ = name;
                    } else {
                        count_value_uses(expr, value_uses);
                    }
                } else if let ForIter::Range { start, end, .. } = iter {
                    count_value_uses(start, value_uses);
                    count_value_uses(end, value_uses);
                }
                if let Some(filter) = filter {
                    count_value_uses(filter, value_uses);
                }
                collect_stream_lets(body, lets, value_uses);
            }
            Stmt::Match {
                scrutinee, arms, ..
            } => {
                count_value_uses(scrutinee, value_uses);
                for arm in arms {
                    match &arm.body {
                        ArmBody::Expr(expr) => count_value_uses(expr, value_uses),
                        ArmBody::Block(block) => collect_stream_lets(block, lets, value_uses),
                        ArmBody::Stmt(stmt) => collect_stream_lets(
                            &Block {
                                stmts: vec![(**stmt).clone()],
                                span: stmt_span(stmt),
                            },
                            lets,
                            value_uses,
                        ),
                    }
                }
            }
            Stmt::Expr { expr, .. } => count_value_uses(expr, value_uses),
            Stmt::Break { .. } | Stmt::Continue { .. } => {}
        }
    }
}

fn count_value_uses(expr: &Expr, uses: &mut ValueUses) {
    let mut stack = vec![expr];
    while let Some(expr) = stack.pop() {
        match &expr.kind {
            ExprKind::Ident(name) => {
                uses.other.insert(name.clone());
            }
            ExprKind::Str(text) => {
                // As in emit_string, an interpolation extends to the first '}'.
                for part in text.split('}') {
                    if let Some((_, expr)) = part.split_once('{') {
                        uses.interpolated.extend(
                            expr.split(|c: char| !c.is_ascii_alphanumeric() && c != '_')
                                .filter(|s| !s.is_empty())
                                .map(str::to_owned),
                        );
                    }
                }
            }
            ExprKind::List(items) => {
                stack.extend(items.iter().rev());
            }
            ExprKind::Map(entries) => {
                for (k, v) in entries.iter().rev() {
                    stack.push(v);
                    stack.push(k);
                }
            }
            ExprKind::StructLit { fields, .. } => {
                stack.extend(fields.iter().rev().map(|(_, value)| value));
            }
            ExprKind::Unary { expr, .. } | ExprKind::Group(expr) | ExprKind::Try { expr } => {
                stack.push(expr);
            }
            ExprKind::Binary { left, right, .. } => {
                stack.push(right);
                stack.push(left);
            }
            ExprKind::Call { callee, args, .. } => {
                for arg in args.iter().rev() {
                    stack.push(&arg.value);
                }
                stack.push(callee);
            }
            ExprKind::Field { base, .. } => stack.push(base),
            ExprKind::Index { base, index } => {
                stack.push(index);
                if let ExprKind::Ident(name) = &base.kind {
                    uses.indexed.insert(name.clone());
                } else {
                    stack.push(base);
                }
            }
            ExprKind::Int(_)
            | ExprKind::Float(_, _)
            | ExprKind::Bool(_)
            | ExprKind::Duration { .. } => {}
        }
    }
}

fn native_of(ty: &Type) -> Option<Native> {
    match &ty.kind {
        TypeKind::Named { name, .. } if name == "i64" => Some(Native::I64),
        TypeKind::Named { name, .. } if name == "f64" => Some(Native::F64),
        TypeKind::Named { name, .. } if name == "bool" => Some(Native::Bool),
        _ => None,
    }
}

fn native_name(name: &str) -> String {
    format!("_nv_{}", sanitize(name))
}

fn native_c_type(native: Native) -> &'static str {
    match native {
        Native::I64 => "int64_t",
        Native::F64 => "double",
        Native::Bool => "int",
    }
}

fn native_field(native: Native) -> &'static str {
    match native {
        Native::I64 => "as.i",
        Native::F64 => "as.f",
        Native::Bool => "as.b",
    }
}

fn box_native(native: Native, expr: &str) -> String {
    match native {
        Native::I64 => format!("rd_i64({expr})"),
        Native::F64 => format!("rd_f64({expr})"),
        Native::Bool => format!("rd_bool({expr})"),
    }
}

fn named_ty(name: &str) -> Type {
    Type {
        kind: TypeKind::Named {
            name: name.into(),
            args: Vec::new(),
        },
        span: crate::span::Span::dummy(),
    }
}

fn ident_name(expr: &Expr) -> Option<String> {
    match &expr.kind {
        ExprKind::Ident(n) => Some(n.clone()),
        _ => None,
    }
}

fn call_name(expr: &Expr) -> Option<String> {
    match &expr.kind {
        ExprKind::Ident(n) => Some(n.clone()),
        ExprKind::Field { base, name } => ident_name(base).map(|m| format!("{m}.{name}")),
        _ => None,
    }
}

fn is_builtin_fn(name: &str) -> bool {
    builtin_c(name).is_some()
}

fn builtin_c(name: &str) -> Option<&'static str> {
    Some(match name {
        "print" => "rd_print",
        "str" => "rd_str_of",
        "i64.parse" => "rd_i64_parse",
        "f64.parse" => "rd_f64_parse",
        "i64.from_f64" => "rd_i64_from_f64",
        "f64.from_i64" => "rd_f64_from_i64",
        "fs.read" => "rd_fs_read",
        "fs.write" => "rd_fs_write",
        "fs.append" => "rd_fs_append",
        "fs.exists" => "rd_fs_exists",
        "fs.remove" => "rd_fs_remove",
        "fs.mkdir" => "rd_fs_mkdir",
        "fs.walk" => "rd_fs_walk",
        "env.args" => "rd_env_args",
        "env.get" => "rd_env_get",
        "env.get_or" => "rd_env_get_or",
        "env.cwd" => "rd_env_cwd",
        "proc.run" => "rd_proc_run",
        "time.sleep" => "rd_time_sleep",
        "time.now_ms" => "rd_time_now_ms",
        "time.duration_ms" => "rd_time_duration_ms",
        "http.get" => "rd_http_get",
        "http.get_timeout" => "rd_http_get_timeout",
        "http.post" => "rd_http_post",
        "http.post_timeout" => "rd_http_post_timeout",
        "json.parse" => "rd_json_parse",
        "json.stringify" => "rd_json_stringify",
        _ => return None,
    })
}

fn binary_c(op: BinaryOp) -> &'static str {
    match op {
        BinaryOp::Add => "rd_add",
        BinaryOp::Sub => "rd_sub",
        BinaryOp::Mul => "rd_mul",
        BinaryOp::Div => "rd_div",
        BinaryOp::Rem => "rd_rem",
        BinaryOp::Eq => "rd_eq",
        BinaryOp::Ne => "rd_ne",
        BinaryOp::Lt => "rd_lt",
        BinaryOp::Le => "rd_le",
        BinaryOp::Gt => "rd_gt",
        BinaryOp::Ge => "rd_ge",
        BinaryOp::And | BinaryOp::Or => unreachable!(),
    }
}

fn method_c(name: &str) -> Option<&'static str> {
    Some(match name {
        "len" => "rd_list_len",
        "push" => "rd_list_push",
        "sort" => "rd_list_sort",
        "join" => "rd_str_join",
        "fmt" => "rd_num_fmt",
        "get" => "rd_list_get_ok",
        "slice" => "rd_list_slice",
        "contains" => "rd_list_contains",
        "get_or" => "rd_map_get_or",
        "has" => "rd_map_has",
        "keys" => "rd_map_keys",
        "set" => "rd_map_set",
        "lines" => "rd_str_lines",
        "split" => "rd_str_split",
        "trim" => "rd_str_trim",
        "starts_with" => "rd_str_starts_with",
        "ends_with" => "rd_str_ends_with",
        "replace" => "rd_str_replace",
        "lower" => "rd_str_lower",
        "upper" => "rd_str_upper",
        "to_i64" => "rd_str_to_i64",
        "to_f64" => "rd_str_to_f64",
        _ => return None,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::check::compile_check;

    #[test]
    fn escape_c_covers_controls_trigraphs_utf8_and_hex_run_on() {
        assert_eq!(escape_c("a\"b\\c"), "a\\\"b\\\\c");
        assert_eq!(escape_c("\n\t\r"), "\\n\\t\\r");
        assert_eq!(escape_c("??/n??="), "\\?\\?/n\\?\\?=");
        assert_eq!(escape_c("\0b"), "\\x00\" \"b");
        assert_eq!(escape_c("\0g"), "\\x00g");
        assert_eq!(escape_c("\u{7f}a"), "\\x7f\" \"a");
        assert_eq!(escape_c("\u{1}ok\u{2}"), "{ok}");
        assert_eq!(escape_c("é"), "\\xc3\\xa9");
        assert_eq!(escape_c("é1"), "\\xc3\\xa9\" \"1");
        assert_eq!(
            escape_c_path("a\0b\"c\\d??/e\n"),
            "a\\x00\" \"b\\\"c\\\\d\\?\\?/e\\n"
        );
        assert_eq!(escape_c_path("\u{1}"), "\\x01");
    }

    #[test]
    fn long_else_if_chain_emits() {
        let mut src = String::from("fn main() -> void {\n    if false {\n    }");
        for _ in 0..3000 {
            src.push_str(" else if false {\n    }");
        }
        src.push_str("\n}\n");
        let (diagnostics, program) = compile_check("elif.rodeo", &src);
        assert!(diagnostics.is_empty(), "{diagnostics:?}");
        let generated = emit_c(&program);
        assert!(
            generated.contains("if (0)"),
            "{}",
            &generated[..generated.len().min(300)]
        );
        assert_eq!(generated.matches("if (0)").count(), 3001);
    }

    #[test]
    fn long_infix_chain_emits() {
        let sum = vec!["1"; 3000].join(" + ");
        let src = format!("fn main() -> void {{\n    let n: i64 = {sum}\n}}\n");
        let (diagnostics, program) = compile_check("infix.rodeo", &src);
        assert!(diagnostics.is_empty(), "{diagnostics:?}");
        let generated = emit_c(&program);
        assert!(
            generated.contains("__builtin_add_overflow"),
            "{}",
            &generated[..generated.len().min(500)]
        );
        assert_eq!(generated.matches("__builtin_add_overflow").count(), 2999);
    }

    #[test]
    fn emit_c_escapes_string_literals() {
        let src = "fn main() -> void {\n    print(\"??/n\")\n    print(\"\\{ok\\}\")\n}\n";
        let (diagnostics, program) = compile_check("escape.rodeo", src);
        assert!(diagnostics.is_empty(), "{diagnostics:?}");
        let generated = emit_c(&program);
        assert!(
            generated.contains(r#"rd_str_static("\?\?/n", 4)"#),
            "{generated}"
        );
        assert!(!generated.contains("??/"), "{generated}");
        assert!(
            generated.contains(r#"rd_str_static("{ok}", 4)"#),
            "{generated}"
        );
        assert!(!generated.as_bytes().contains(&0), "{generated}");
    }
}
