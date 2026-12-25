use crate::ast::*;
use crate::lexer::DurationUnit;
use std::collections::HashMap;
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
    };
    g.collect(program);
    g.out.push_str("#include \"rodeo_rt.h\"\n\n");
    for item in &program.items {
        if let Item::Fn(f) = item {
            let _ = writeln!(
                g.out,
                "RdVal rd_fn_{}({});",
                sanitize(&f.name),
                params_decl(f)
            );
        }
    }
    g.out.push('\n');
    for item in &program.items {
        if let Item::Fn(f) = item {
            g.emit_fn(f);
        }
    }
    g.out.push_str(
        "int main(int argc, char **argv) {\n    rd_init(argc, argv);\n    return rd_main_status(rd_fn_main());\n}\n",
    );
    g.out
}

struct Gen {
    out: String,
    tmp: u32,
    enums: HashMap<String, String>,
    structs: HashMap<String, Vec<String>>,
    field_tys: HashMap<String, Vec<(String, Type)>>,
    current_ret: Option<Type>,
    main_epilogue: Option<String>,
    in_main: bool,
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
                Item::Fn(_) => {}
            }
        }
    }

    fn emit_fn(&mut self, f: &FnDecl) {
        self.current_ret = Some(f.ret.clone());
        self.in_main = f.name == "main";
        let _ = writeln!(
            self.out,
            "RdVal rd_fn_{}({}) {{",
            sanitize(&f.name),
            params_decl(f)
        );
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

    fn emit_block(&mut self, block: &Block) {
        for stmt in &block.stmts {
            self.emit_stmt(stmt);
        }
    }

    fn emit_stmt(&mut self, stmt: &Stmt) {
        match stmt {
            Stmt::Let { name, value, .. } => {
                let v = self.emit_expr(value);
                let _ = writeln!(self.out, "    RdVal {} = {};", sanitize(name), v);
            }
            Stmt::Assign { target, value, .. } => {
                if let (
                    ExprKind::Ident(name),
                    ExprKind::Binary {
                        op: BinaryOp::Add,
                        left,
                        right,
                    },
                ) = (&target.kind, &value.kind)
                {
                    if matches!(&left.kind, ExprKind::Ident(n) if n == name) {
                        let rhs = self.emit_expr(right);
                        let _ = writeln!(
                            self.out,
                            "    {} = rd_str_append({}, {});",
                            sanitize(name),
                            sanitize(name),
                            rhs
                        );
                        return;
                    }
                }
                let v = self.emit_expr(value);
                self.emit_assign(target, &v);
            }
            Stmt::Return { value, .. } => {
                self.emit_main_epilogue();
                if let Some(value) = value {
                    let v = self.emit_expr(value);
                    if self.current_ret.as_ref().is_some_and(is_result_type) {
                        let tmp = self.fresh("ret");
                        let _ = writeln!(self.out, "    RdVal {tmp} = {v};");
                        let _ = writeln!(
                            self.out,
                            "    if ({tmp}.tag == RD_OK || {tmp}.tag == RD_ERR) return {tmp};"
                        );
                        let _ = writeln!(self.out, "    return rd_ok({tmp});");
                    } else {
                        let _ = writeln!(self.out, "    return {};", v);
                    }
                } else if self
                    .current_ret
                    .as_ref()
                    .is_some_and(|ty| is_result_type(ty) && returns_voidish(ty))
                {
                    self.out.push_str("    return rd_ok(rd_void());\n");
                } else {
                    self.out.push_str("    return rd_void();\n");
                }
            }
            Stmt::Break { .. } => self.out.push_str("    break;\n"),
            Stmt::Continue { .. } => self.out.push_str("    continue;\n"),
            Stmt::If {
                cond,
                then_block,
                else_branch,
                ..
            } => {
                let c = self.emit_expr(cond);
                let _ = writeln!(self.out, "    if ({}.as.b) {{", c);
                self.emit_block(then_block);
                self.out.push_str("    }");
                match else_branch {
                    Some(ElseBranch::Else(b)) => {
                        self.out.push_str(" else {\n");
                        self.emit_block(b);
                        self.out.push_str("    }\n");
                    }
                    Some(ElseBranch::ElseIf(s)) => {
                        self.out.push_str(" else {\n");
                        self.emit_stmt(s);
                        self.out.push_str("    }\n");
                    }
                    None => self.out.push('\n'),
                }
            }
            Stmt::While { cond, body, .. } => {
                self.out.push_str("    while (1) {\n");
                let c = self.emit_expr(cond);
                let _ = writeln!(self.out, "        if (!{}.as.b) break;", c);
                self.emit_block(body);
                self.out.push_str("    }\n");
            }
            Stmt::For {
                name,
                iter,
                filter,
                body,
                ..
            } => self.emit_for(name, iter, filter.as_ref(), body),
            Stmt::Match {
                scrutinee, arms, ..
            } => self.emit_match(scrutinee, arms),
            Stmt::Expr { expr, .. } => {
                let v = self.emit_expr(expr);
                let _ = writeln!(self.out, "    (void){};", v);
            }
        }
    }

    fn emit_for(&mut self, name: &str, iter: &ForIter, filter: Option<&Expr>, body: &Block) {
        match iter {
            ForIter::Range { start, end, .. } => {
                let a = self.emit_expr(start);
                let b = self.emit_expr(end);
                let i = self.fresh("i");
                let _ = writeln!(
                    self.out,
                    "    for (int64_t {i} = {}.as.i; {i} < {}.as.i; {i}++) {{",
                    a, b
                );
                let _ = writeln!(self.out, "        RdVal {} = rd_i64({i});", sanitize(name));
                if let Some(filter) = filter {
                    let c = self.emit_expr(filter);
                    let _ = writeln!(self.out, "        if (!{}.as.b) continue;", c);
                }
                self.emit_block(body);
                self.out.push_str("    }\n");
            }
            ForIter::Expr(expr) => {
                let list = self.emit_expr(expr);
                let i = self.fresh("i");
                let _ = writeln!(
                    self.out,
                    "    for (int64_t {i} = 0; {i} < {}.as.list->len; {i}++) {{",
                    list
                );
                let _ = writeln!(
                    self.out,
                    "        RdVal {} = {}.as.list->data[{i}];",
                    sanitize(name),
                    list
                );
                if let Some(filter) = filter {
                    let c = self.emit_expr(filter);
                    let _ = writeln!(self.out, "        if (!{}.as.b) continue;", c);
                }
                self.emit_block(body);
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
                                "        RdVal {} = _m.as.st->fields[0];",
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
                let _ = writeln!(
                    self.out,
                    "    {{ RdVal _b = {}; for (int64_t _i = 0; _i < _b.as.st->len; _i++) if (strcmp(_b.as.st->names[_i], \"{}\") == 0) _b.as.st->fields[_i] = {}; }}",
                    b,
                    escape_c(name),
                    value
                );
            }
            ExprKind::Index { base, index } => {
                let b = self.emit_expr(base);
                let i = self.emit_expr(index);
                let _ = writeln!(
                    self.out,
                    "    if ({b}.tag == RD_LIST) {{ {b}.as.list->data[{i}.as.i] = {value}; }} else {{ rd_map_set({b}, {i}, {value}); }}",
                    b = b,
                    i = i,
                    value = value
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
            ExprKind::Float(v) => format!("rd_f64({v:?})"),
            ExprKind::Bool(v) => format!("rd_bool({})", if *v { 1 } else { 0 }),
            ExprKind::Duration { amount, unit } => {
                let ms = duration_ms(*amount, *unit);
                format!("rd_dur({ms})")
            }
            ExprKind::Str(s) => self.emit_string(s),
            ExprKind::Ident(name) => {
                if self.enums.contains_key(name) {
                    format!("rd_enum_new(\"{}\", 0, rd_void())", escape_c(name))
                } else {
                    sanitize(name)
                }
            }
            ExprKind::List(items) => {
                let t = self.fresh("list");
                let _ = writeln!(self.out, "    RdVal {t} = rd_list_new();");
                for item in items {
                    let v = self.emit_expr(item);
                    let _ = writeln!(self.out, "    rd_list_push({t}, {v});");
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
            ExprKind::Binary { op, left, right } => {
                let a = self.emit_expr(left);
                let b = self.emit_expr(right);
                let f = match op {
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
                };
                format!("{f}({a}, {b})")
            }
            ExprKind::Field { base, name } => {
                if let ExprKind::Ident(module) = &base.kind {
                    let q = format!("{module}.{name}");
                    if is_builtin_fn(&q) {
                        return q;
                    }
                }
                let b = self.emit_expr(base);
                format!("rd_struct_get({b}, \"{}\")", escape_c(name))
            }
            ExprKind::Index { base, index } => {
                let b = self.emit_expr(base);
                let i = self.emit_expr(index);
                let t = self.fresh("idx");
                let _ = writeln!(
                    self.out,
                    "    RdVal {t} = ({b}.tag == RD_MAP) ? rd_map_get({b}, {i}) : rd_list_get({b}, {i});"
                );
                t
            }
            ExprKind::Try { expr } => {
                let v = self.emit_expr(expr);
                let t = self.fresh("try");
                let _ = writeln!(self.out, "    RdVal {t} = {v};");
                let _ = writeln!(self.out, "    if ({t}.tag == RD_ERR) return {t};");
                let u = self.fresh("ok");
                let _ = writeln!(self.out, "    RdVal {u} = {t}.as.st->fields[0];");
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

    fn emit_call_typed(&mut self, callee: &Expr, type_args: &[Type], args: &[Arg]) -> String {
        let mut argv = Vec::new();
        for a in args {
            argv.push(self.emit_expr(&a.value));
        }
        if call_name(callee).as_deref() == Some("json.parse") {
            let desc = type_args
                .first()
                .map(|t| self.type_desc(t))
                .unwrap_or_else(|| "any".into());
            let s = argv
                .first()
                .cloned()
                .unwrap_or_else(|| "rd_str_lit(\"\", 0)".into());
            return format!("rd_json_parse({s}, \"{}\")", escape_c(&desc));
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
            return format!("rd_task_map({xs}, {f})");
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
                        .unwrap_or_else(|| "rd_error(rd_str_lit(\"error\", 5))".into())
                );
            }
            if name == "Error" {
                return format!(
                    "rd_error({})",
                    argv.first()
                        .cloned()
                        .unwrap_or_else(|| "rd_str_lit(\"\", 0)".into())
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
            return format!("rd_str_lit(\"{}\", {})", escape_c(&decoded), decoded.len());
        }
        let mut parts: Vec<String> = Vec::new();
        let chars: Vec<char> = s.chars().collect();
        let mut i = 0;
        let mut lit = String::new();
        while i < chars.len() {
            if chars[i] == '{' {
                if !lit.is_empty() {
                    parts.push(format!("rd_str_lit(\"{}\", {})", escape_c(&lit), lit.len()));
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
            parts.push(format!("rd_str_lit(\"{}\", {})", escape_c(&lit), lit.len()));
        }
        if parts.is_empty() {
            return "rd_str_lit(\"\", 0)".into();
        }
        let mut acc = parts[0].clone();
        for p in parts.iter().skip(1) {
            acc = format!("rd_concat({acc}, {p})");
        }
        acc
    }

    fn emit_interp(&mut self, expr: &str) -> String {
        let lexed = crate::lexer::lex("interp", expr);
        let parsed = crate::parser::parse_expression("interp", lexed.tokens);
        if let Some(parsed_expr) = parsed.expr {
            let v = self.emit_expr(&parsed_expr);
            format!("rd_str_of({v})")
        } else {
            "rd_str_lit(\"\", 0)".into()
        }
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

    fn fresh(&mut self, prefix: &str) -> String {
        self.tmp += 1;
        format!("_{prefix}{}", self.tmp)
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
    let mut out = String::new();
    for c in s.chars() {
        match c {
            '\\' => out.push_str("\\\\"),
            '"' => out.push_str("\\\""),
            '\n' => out.push_str("\\n"),
            '\t' => out.push_str("\\t"),
            '\r' => out.push_str("\\r"),
            '\u{1}' => out.push('{'),
            '\u{2}' => out.push('}'),
            c => out.push(c),
        }
    }
    out
}

fn duration_ms(amount: i64, unit: DurationUnit) -> i64 {
    unit.millis(amount).unwrap_or(0)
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
