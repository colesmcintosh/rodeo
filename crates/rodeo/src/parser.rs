use crate::ast::*;
use crate::diag::Diagnostic;
use crate::lexer::{Token, TokenKind};
use crate::span::Span;

pub struct ParseOutput {
    pub program: Program,
    pub diagnostics: Vec<Diagnostic>,
}

pub struct ExprParseOutput {
    pub expr: Option<Expr>,
    pub diagnostics: Vec<Diagnostic>,
}

pub fn parse_expression(file: &str, tokens: Vec<Token>) -> ExprParseOutput {
    let mut parser = Parser {
        file: file.to_string(),
        tokens,
        index: 0,
        diagnostics: Vec::new(),
        allow_struct_lit: true,
        depth: 0,
    };
    let expr = parser.parse_expr();
    if expr.is_some() && !parser.at_eof() && !matches!(parser.peek_kind(), TokenKind::Newline) {
        parser.error(
            parser.peek_span(),
            "E0163",
            "expected the end of the interpolation expression",
            "use a single expression inside `{...}`",
        );
    }
    ExprParseOutput {
        expr,
        diagnostics: parser.diagnostics,
    }
}

pub fn parse(file: &str, tokens: Vec<Token>) -> ParseOutput {
    Parser {
        file: file.to_string(),
        tokens,
        index: 0,
        diagnostics: Vec::new(),
        allow_struct_lit: true,
        depth: 0,
    }
    .parse_program()
}

/// One REPL input: a top-level item, a statement, or a bare expression.
#[derive(Debug, Clone, PartialEq)]
#[allow(clippy::large_enum_variant)]
pub enum ReplInput {
    Empty,
    Item(Item),
    Stmt(Stmt),
}

pub struct ReplParseOutput {
    pub input: ReplInput,
    pub diagnostics: Vec<Diagnostic>,
}

/// Parse a single REPL entry. Top-level `struct` / `enum` / `fn` are items;
/// everything else is parsed as a statement (bindings, control flow, expressions).
pub fn parse_repl(file: &str, tokens: Vec<Token>) -> ReplParseOutput {
    Parser {
        file: file.to_string(),
        tokens,
        index: 0,
        diagnostics: Vec::new(),
        allow_struct_lit: true,
        depth: 0,
    }
    .parse_repl_input()
}

/// True when the source looks unfinished: open delimiters, or a trailing
/// operator / comma / `.` / `:` that the grammar treats as a continued line.
pub fn repl_needs_more(source: &str) -> bool {
    let mut paren = 0i32;
    let mut brace = 0i32;
    let mut bracket = 0i32;
    let mut chars = source.chars().peekable();
    while let Some(c) = chars.next() {
        match c {
            '/' if chars.peek() == Some(&'/') => {
                for n in chars.by_ref() {
                    if n == '\n' {
                        break;
                    }
                }
            }
            '"' => {
                while let Some(n) = chars.next() {
                    if n == '\\' {
                        let _ = chars.next();
                    } else if n == '"' {
                        break;
                    }
                }
            }
            '(' => paren += 1,
            ')' => paren -= 1,
            '{' => brace += 1,
            '}' => brace -= 1,
            '[' => bracket += 1,
            ']' => bracket -= 1,
            _ => {}
        }
    }
    if paren > 0 || brace > 0 || bracket > 0 {
        return true;
    }
    let trimmed = source.trim_end();
    if trimmed.is_empty() {
        return false;
    }
    matches!(
        trimmed.chars().last(),
        Some('+' | '-' | '*' | '/' | '%' | '=' | '<' | '>' | '!' | '&' | '|' | ',' | '.' | ':')
    ) || trimmed.ends_with("&&")
        || trimmed.ends_with("||")
        || trimmed.ends_with("==")
        || trimmed.ends_with("!=")
        || trimmed.ends_with("<=")
        || trimmed.ends_with(">=")
        || trimmed.ends_with("->")
}

const MAX_NESTING: u32 = 256;

struct Parser {
    file: String,
    tokens: Vec<Token>,
    index: usize,
    diagnostics: Vec<Diagnostic>,
    allow_struct_lit: bool,
    depth: u32,
}

impl Parser {
    fn parse_program(mut self) -> ParseOutput {
        let mut items = Vec::new();
        self.skip_newlines();
        while !self.at_eof() {
            if let Some(item) = self.parse_item() {
                items.push(item);
            } else {
                self.recover_item();
            }
            self.skip_newlines();
        }
        ParseOutput {
            program: Program { items },
            diagnostics: self.diagnostics,
        }
    }

    fn parse_repl_input(mut self) -> ReplParseOutput {
        self.skip_newlines();
        if self.at_eof() {
            return ReplParseOutput {
                input: ReplInput::Empty,
                diagnostics: self.diagnostics,
            };
        }
        let input = match self.peek_kind() {
            TokenKind::Struct | TokenKind::Enum | TokenKind::Fn => match self.parse_item() {
                Some(item) => ReplInput::Item(item),
                None => ReplInput::Empty,
            },
            _ => match self.parse_stmt() {
                Some(stmt) => ReplInput::Stmt(stmt),
                None => ReplInput::Empty,
            },
        };
        self.skip_newlines();
        if !self.at_eof() {
            let span = self.peek_span();
            self.error(
                span,
                "E0167",
                "unexpected input after the REPL entry",
                "enter one definition, statement, or expression at a time",
            );
        }
        ReplParseOutput {
            input,
            diagnostics: self.diagnostics,
        }
    }

    fn parse_item(&mut self) -> Option<Item> {
        match self.peek_kind() {
            TokenKind::Struct => self.parse_struct().map(Item::Struct),
            TokenKind::Enum => self.parse_enum().map(Item::Enum),
            TokenKind::Fn => self.parse_fn().map(Item::Fn),
            _ => {
                let span = self.peek_span();
                self.error(
                    span,
                    "E0101",
                    "expected `struct`, `enum`, or `fn` at the top level",
                    "move this statement inside `fn main() -> !void { ... }`",
                );
                None
            }
        }
    }

    fn parse_struct(&mut self) -> Option<StructDecl> {
        let start = self.expect(TokenKind::Struct, "E0102", "expected `struct`")?;
        let (name, name_span) = self.expect_ident("E0103", "expected a struct name")?;
        self.expect(TokenKind::LBrace, "E0104", "expected `{` after struct name")?;
        self.skip_newlines();
        let mut fields = Vec::new();
        while !self.check(&TokenKind::RBrace) && !self.at_eof() {
            let (fname, fspan) = self.expect_ident("E0105", "expected a field name")?;
            self.expect(TokenKind::Colon, "E0106", "expected `:` after field name")?;
            let ty = self.parse_type()?;
            fields.push(Field {
                name: fname,
                ty,
                span: fspan,
            });
            self.skip_newlines();
            if self.check(&TokenKind::Comma) {
                self.bump();
                self.skip_newlines();
            }
        }
        let end = self.expect(TokenKind::RBrace, "E0107", "expected `}` to close struct")?;
        Some(StructDecl {
            name,
            fields,
            span: start.merge(end),
        })
        .inspect(|_| {
            let _ = name_span;
        })
    }

    fn parse_enum(&mut self) -> Option<EnumDecl> {
        let start = self.expect(TokenKind::Enum, "E0108", "expected `enum`")?;
        let (name, _) = self.expect_ident("E0109", "expected an enum name")?;
        self.expect(TokenKind::LBrace, "E0110", "expected `{` after enum name")?;
        self.skip_newlines();
        let mut variants = Vec::new();
        while !self.check(&TokenKind::RBrace) && !self.at_eof() {
            let (vname, vspan) = self.expect_ident("E0111", "expected a variant name")?;
            let mut payload = Vec::new();
            if self.check(&TokenKind::LParen) {
                self.bump();
                self.skip_newlines();
                while !self.check(&TokenKind::RParen) && !self.at_eof() {
                    let (pname, pspan) = self.expect_ident("E0112", "expected a payload name")?;
                    self.expect(TokenKind::Colon, "E0113", "expected `:` after payload name")?;
                    let ty = self.parse_type()?;
                    payload.push(Field {
                        name: pname,
                        ty,
                        span: pspan,
                    });
                    self.skip_newlines();
                    if self.check(&TokenKind::Comma) {
                        self.bump();
                        self.skip_newlines();
                    } else {
                        break;
                    }
                }
                self.expect(
                    TokenKind::RParen,
                    "E0114",
                    "expected `)` after variant payload",
                )?;
            }
            variants.push(Variant {
                name: vname,
                payload,
                span: vspan,
            });
            self.skip_newlines();
            if self.check(&TokenKind::Comma) {
                self.bump();
                self.skip_newlines();
            }
        }
        let end = self.expect(TokenKind::RBrace, "E0115", "expected `}` to close enum")?;
        Some(EnumDecl {
            name,
            variants,
            span: start.merge(end),
        })
    }

    fn parse_fn(&mut self) -> Option<FnDecl> {
        let start = self.expect(TokenKind::Fn, "E0116", "expected `fn`")?;
        let (name, _) = self.expect_ident("E0117", "expected a function name")?;
        self.expect(
            TokenKind::LParen,
            "E0118",
            "expected `(` after function name",
        )?;
        self.skip_newlines();
        let mut params = Vec::new();
        while !self.check(&TokenKind::RParen) && !self.at_eof() {
            let (pname, pspan) = self.expect_ident("E0119", "expected a parameter name")?;
            self.expect(TokenKind::Colon, "E0120", "expected `:` and a type after the parameter name; every parameter is explicitly typed")?;
            let ty = self.parse_type()?;
            params.push(Field {
                name: pname,
                ty,
                span: pspan,
            });
            self.skip_newlines();
            if self.check(&TokenKind::Comma) {
                self.bump();
                self.skip_newlines();
            } else {
                break;
            }
        }
        self.expect(TokenKind::RParen, "E0121", "expected `)` after parameters")?;
        self.expect(
            TokenKind::Arrow,
            "E0122",
            "expected `->` and a return type; every function return is explicitly typed",
        )?;
        let ret = self.parse_type()?;
        let body = self.parse_block()?;
        Some(FnDecl {
            name,
            params,
            ret,
            span: start.merge(body.span),
            body,
        })
    }

    fn parse_type(&mut self) -> Option<Type> {
        if !self.enter_nesting() {
            return None;
        }
        self.skip_newlines();
        let start = self.peek_span();
        let ty = self.parse_type_inner(start);
        self.leave_nesting();
        ty
    }

    fn parse_type_inner(&mut self, start: Span) -> Option<Type> {
        if self.check(&TokenKind::Bang) {
            self.bump();
            let inner = self.parse_type()?;
            return Some(Type {
                span: start.merge(inner.span),
                kind: TypeKind::Result(Box::new(inner)),
            });
        }
        if self.check(&TokenKind::LBracket) {
            self.bump();
            let inner = self.parse_type()?;
            let end = self.expect(
                TokenKind::RBracket,
                "E0123",
                "expected `]` to close list type",
            )?;
            return Some(Type {
                span: start.merge(end),
                kind: TypeKind::List(Box::new(inner)),
            });
        }
        if self.check(&TokenKind::LBrace) {
            self.bump();
            let key = self.parse_type()?;
            self.expect(
                TokenKind::Colon,
                "E0124",
                "expected `:` in map type `{K: V}`",
            )?;
            let value = self.parse_type()?;
            let end = self.expect(TokenKind::RBrace, "E0125", "expected `}` to close map type")?;
            return Some(Type {
                span: start.merge(end),
                kind: TypeKind::Map {
                    key: Box::new(key),
                    value: Box::new(value),
                },
            });
        }
        let (mut name, mut span) = self.expect_ident("E0126", "expected a type name")?;
        if self.check(&TokenKind::Dot) {
            self.bump();
            let (rest, rest_span) = self.expect_ident("E0127", "expected a type name after `.`")?;
            name = format!("{name}.{rest}");
            span = span.merge(rest_span);
        }
        let mut args = Vec::new();
        if self.check(&TokenKind::Lt) {
            self.bump();
            self.skip_newlines();
            while !self.check(&TokenKind::Gt) && !self.at_eof() {
                args.push(self.parse_type()?);
                self.skip_newlines();
                if self.check(&TokenKind::Comma) {
                    self.bump();
                    self.skip_newlines();
                } else {
                    break;
                }
            }
            let end = self.expect(
                TokenKind::Gt,
                "E0128",
                "expected `>` to close type arguments",
            )?;
            span = span.merge(end);
        }
        Some(Type {
            kind: TypeKind::Named { name, args },
            span,
        })
    }

    fn parse_block(&mut self) -> Option<Block> {
        if !self.enter_nesting() {
            return None;
        }
        let block = self.parse_block_inner();
        self.leave_nesting();
        block
    }

    fn parse_block_inner(&mut self) -> Option<Block> {
        let start = self.expect(TokenKind::LBrace, "E0130", "expected `{` to start a block")?;
        self.skip_newlines();
        let mut stmts = Vec::new();
        while !self.check(&TokenKind::RBrace) && !self.at_eof() {
            if let Some(stmt) = self.parse_stmt() {
                stmts.push(stmt);
            } else {
                self.recover_stmt();
            }
            if self.check(&TokenKind::Newline) {
                self.skip_newlines();
            } else if !self.check(&TokenKind::RBrace) && !self.at_eof() {
                let span = self.peek_span();
                self.error(
                    span,
                    "E0131",
                    "expected a newline between statements",
                    "put each statement on its own line; Rodeo has no semicolons",
                );
                self.recover_stmt();
                self.skip_newlines();
            }
        }
        let end = self.expect(TokenKind::RBrace, "E0132", "expected `}` to close block")?;
        Some(Block {
            stmts,
            span: start.merge(end),
        })
    }

    fn parse_stmt(&mut self) -> Option<Stmt> {
        self.skip_newlines();
        match self.peek_kind() {
            TokenKind::Let | TokenKind::Var => self.parse_binding(),
            TokenKind::Return => self.parse_return(),
            TokenKind::Break => {
                let span = self.bump().span;
                Some(Stmt::Break { span })
            }
            TokenKind::Continue => {
                let span = self.bump().span;
                Some(Stmt::Continue { span })
            }
            TokenKind::If => self.parse_if(),
            TokenKind::While => self.parse_while(),
            TokenKind::For => self.parse_for(),
            TokenKind::Match => self.parse_match(),
            _ => self.parse_assign_or_expr(),
        }
    }

    fn parse_binding(&mut self) -> Option<Stmt> {
        let start = self.peek_span();
        let mutable = matches!(self.peek_kind(), TokenKind::Var);
        self.bump();
        let (name, _) = self.expect_ident("E0133", "expected a binding name")?;
        if !self.check(&TokenKind::Colon) {
            let span = self.peek_span();
            self.error(
                span,
                "E0134",
                format!("missing type on `{name}`"),
                format!(
                    "write `{} {name}: Type = ...` with an explicit type",
                    if mutable { "var" } else { "let" }
                ),
            );
            return None;
        }
        self.bump();
        let ty = self.parse_type()?;
        self.expect(TokenKind::Eq, "E0135", "expected `=` in binding")?;
        let value = self.parse_expr()?;
        Some(Stmt::Let {
            mutable,
            name,
            ty,
            span: start.merge(value.span),
            value,
        })
    }

    fn parse_return(&mut self) -> Option<Stmt> {
        let start = self.bump().span;
        if self.at_stmt_end() {
            return Some(Stmt::Return {
                value: None,
                span: start,
            });
        }
        let value = self.parse_expr()?;
        Some(Stmt::Return {
            span: start.merge(value.span),
            value: Some(value),
        })
    }

    fn parse_if(&mut self) -> Option<Stmt> {
        // Else-if does not consume the nesting budget. Walk the chain on the
        // heap so thousands of branches cannot overflow the native stack.
        let mut keyword = self.expect(TokenKind::If, "E0136", "expected `if`")?;
        let mut clauses = Vec::new();
        let mut otherwise = None;
        loop {
            let cond = self.parse_expr_no_struct()?;
            let then_block = self.parse_block()?;
            clauses.push((keyword, cond, then_block));
            if !self.check(&TokenKind::Else) {
                break;
            }
            self.bump();
            if self.check(&TokenKind::If) {
                keyword = self.bump().span;
                continue;
            }
            otherwise = Some(self.parse_block()?);
            break;
        }
        let mut else_branch = otherwise.map(ElseBranch::Else);
        while let Some((keyword, cond, then_block)) = clauses.pop() {
            let end = match &else_branch {
                Some(ElseBranch::Else(block)) => block.span,
                Some(ElseBranch::ElseIf(stmt)) => stmt_span(stmt),
                None => then_block.span,
            };
            let stmt = Stmt::If {
                span: keyword.merge(end),
                cond,
                then_block,
                else_branch,
            };
            if clauses.is_empty() {
                return Some(stmt);
            }
            else_branch = Some(ElseBranch::ElseIf(Box::new(stmt)));
        }
        None
    }

    fn parse_while(&mut self) -> Option<Stmt> {
        let start = self.expect(TokenKind::While, "E0137", "expected `while`")?;
        let cond = self.parse_expr_no_struct()?;
        let body = self.parse_block()?;
        Some(Stmt::While {
            cond,
            span: start.merge(body.span),
            body,
        })
    }

    fn parse_for(&mut self) -> Option<Stmt> {
        let start = self.expect(TokenKind::For, "E0138", "expected `for`")?;
        let (name, _) = self.expect_ident("E0139", "expected a loop variable")?;
        if !self.check(&TokenKind::Colon) {
            let span = self.peek_span();
            self.error(
                span,
                "E0140",
                format!("missing type on loop variable `{name}`"),
                format!("write `for {name}: Type in ...`"),
            );
            return None;
        }
        self.bump();
        let ty = self.parse_type()?;
        self.expect(
            TokenKind::In,
            "E0141",
            "expected `in` after loop variable type",
        )?;
        let first = self.parse_expr_no_struct()?;
        let iter = if self.check(&TokenKind::DotDot) {
            let dots = self.bump().span;
            let end = self.parse_expr_no_struct()?;
            ForIter::Range {
                start: first,
                span: dots.merge(end.span),
                end,
            }
        } else {
            ForIter::Expr(first)
        };
        let filter = if self.check(&TokenKind::Where) {
            self.bump();
            Some(self.parse_expr_no_struct()?)
        } else {
            None
        };
        let body = self.parse_block()?;
        Some(Stmt::For {
            name,
            ty,
            iter,
            filter,
            span: start.merge(body.span),
            body,
        })
    }

    fn parse_match(&mut self) -> Option<Stmt> {
        let start = self.expect(TokenKind::Match, "E0142", "expected `match`")?;
        let scrutinee = self.parse_expr_no_struct()?;
        self.expect(TokenKind::LBrace, "E0143", "expected `{` after match value")?;
        self.skip_newlines();
        let mut arms = Vec::new();
        while !self.check(&TokenKind::RBrace) && !self.at_eof() {
            let pattern = self.parse_pattern()?;
            self.expect(TokenKind::Eq, "E0144", "expected `=>` after match pattern")?;
            // `=>` is Eq then Gt? We lex `=` and `>`. Handle that.
            // Wait, I consumed Eq. Need Gt.
            self.expect(TokenKind::Gt, "E0144", "expected `=>` after match pattern")?;
            let body = if self.check(&TokenKind::LBrace) {
                ArmBody::Block(self.parse_block()?)
            } else if self.check(&TokenKind::Return) {
                ArmBody::Stmt(Box::new(self.parse_return()?))
            } else if matches!(self.peek_kind(), TokenKind::Break | TokenKind::Continue) {
                let keyword = if self.check(&TokenKind::Break) {
                    "break"
                } else {
                    "continue"
                };
                self.error(
                    self.peek_span(),
                    "E0163",
                    format!("`{keyword}` needs a block in a match arm"),
                    format!("write `=> {{ {keyword} }}`"),
                );
                // Consume the statement so later arms are still parsed.
                ArmBody::Stmt(Box::new(self.parse_stmt()?))
            } else {
                match self.parse_assign_or_expr()? {
                    Stmt::Assign {
                        target,
                        value,
                        span,
                    } => ArmBody::Stmt(Box::new(Stmt::Assign {
                        target,
                        value,
                        span,
                    })),
                    Stmt::Expr { expr, .. } => ArmBody::Expr(expr),
                    other => ArmBody::Stmt(Box::new(other)),
                }
            };
            let span = pattern_span(&pattern).merge(arm_body_span(&body));
            arms.push(MatchArm {
                pattern,
                body,
                span,
            });
            self.skip_newlines();
            if self.check(&TokenKind::Comma) {
                self.bump();
                self.skip_newlines();
            }
        }
        let end = self.expect(TokenKind::RBrace, "E0145", "expected `}` to close match")?;
        Some(Stmt::Match {
            scrutinee,
            arms,
            span: start.merge(end),
        })
    }

    fn parse_pattern(&mut self) -> Option<Pattern> {
        self.skip_newlines();
        let span = self.peek_span();
        match self.peek_kind().clone() {
            TokenKind::Ident(name) if name == "_" => {
                self.bump();
                Some(Pattern::Wildcard { span })
            }
            TokenKind::True => {
                self.bump();
                Some(Pattern::Bool { value: true, span })
            }
            TokenKind::False => {
                self.bump();
                Some(Pattern::Bool { value: false, span })
            }
            TokenKind::Ident(name) => {
                self.bump();
                let mut binding = Vec::new();
                if self.check(&TokenKind::LParen) {
                    self.bump();
                    self.skip_newlines();
                    while !self.check(&TokenKind::RParen) && !self.at_eof() {
                        let (bname, _) =
                            self.expect_ident("E0146", "expected a payload binding name")?;
                        if !self.check(&TokenKind::Colon) {
                            let s = self.peek_span();
                            self.error(
                                s,
                                "E0147",
                                format!("missing type on match payload `{bname}`"),
                                format!("write `{name}({bname}: Type)`"),
                            );
                            return None;
                        }
                        self.bump();
                        let ty = self.parse_type()?;
                        binding.push((bname, ty));
                        self.skip_newlines();
                        if self.check(&TokenKind::Comma) {
                            self.bump();
                            self.skip_newlines();
                        } else {
                            break;
                        }
                    }
                    self.expect(
                        TokenKind::RParen,
                        "E0148",
                        "expected `)` after match payload",
                    )?;
                }
                Some(Pattern::Variant {
                    name,
                    binding,
                    span: span.merge(self.prev_span()),
                })
            }
            _ => {
                self.error(
                    span,
                    "E0149",
                    "expected a match pattern",
                    "use a variant name, `Ok(value: T)`, `Err(error: Error)`, `true`, `false`, or `_`",
                );
                None
            }
        }
    }

    fn parse_assign_or_expr(&mut self) -> Option<Stmt> {
        let expr = self.parse_expr()?;
        if self.check(&TokenKind::Eq) {
            self.bump();
            let value = self.parse_expr()?;
            return Some(Stmt::Assign {
                span: expr.span.merge(value.span),
                target: expr,
                value,
            });
        }
        Some(Stmt::Expr {
            span: expr.span,
            expr,
        })
    }

    fn enter_nesting(&mut self) -> bool {
        self.depth += 1;
        if self.depth > MAX_NESTING {
            self.error(
                self.peek_span(),
                "E0166",
                "expression nesting is too deep",
                "reduce nested parentheses, lists, or blocks",
            );
            return false;
        }
        true
    }

    fn leave_nesting(&mut self) {
        self.depth = self.depth.saturating_sub(1);
    }

    fn parse_expr(&mut self) -> Option<Expr> {
        if !self.enter_nesting() {
            return None;
        }
        let expr = self.parse_or();
        self.leave_nesting();
        expr
    }

    fn parse_expr_no_struct(&mut self) -> Option<Expr> {
        let prev = self.allow_struct_lit;
        self.allow_struct_lit = false;
        let expr = self.parse_or();
        self.allow_struct_lit = prev;
        expr
    }

    fn parse_or(&mut self) -> Option<Expr> {
        let mut left = self.parse_and()?;
        while self.check(&TokenKind::PipePipe) {
            self.bump();
            self.skip_newlines();
            let right = self.parse_and()?;
            left = binary(BinaryOp::Or, left, right);
        }
        Some(left)
    }

    fn parse_and(&mut self) -> Option<Expr> {
        let mut left = self.parse_eq()?;
        while self.check(&TokenKind::AmpAmp) {
            self.bump();
            self.skip_newlines();
            let right = self.parse_eq()?;
            left = binary(BinaryOp::And, left, right);
        }
        Some(left)
    }

    fn parse_eq(&mut self) -> Option<Expr> {
        let mut left = self.parse_cmp()?;
        loop {
            let op = match self.peek_kind() {
                TokenKind::EqEq => BinaryOp::Eq,
                TokenKind::BangEq => BinaryOp::Ne,
                _ => break,
            };
            self.bump();
            self.skip_newlines();
            let right = self.parse_cmp()?;
            left = binary(op, left, right);
        }
        Some(left)
    }

    fn parse_cmp(&mut self) -> Option<Expr> {
        let mut left = self.parse_add()?;
        loop {
            let op = match self.peek_kind() {
                TokenKind::Lt => BinaryOp::Lt,
                TokenKind::LtEq => BinaryOp::Le,
                TokenKind::Gt => BinaryOp::Gt,
                TokenKind::GtEq => BinaryOp::Ge,
                _ => break,
            };
            self.bump();
            self.skip_newlines();
            let right = self.parse_add()?;
            left = binary(op, left, right);
        }
        Some(left)
    }

    fn parse_add(&mut self) -> Option<Expr> {
        let mut left = self.parse_mul()?;
        loop {
            let op = match self.peek_kind() {
                TokenKind::Plus => BinaryOp::Add,
                TokenKind::Minus => BinaryOp::Sub,
                _ => break,
            };
            self.bump();
            self.skip_newlines();
            let right = self.parse_mul()?;
            left = binary(op, left, right);
        }
        Some(left)
    }

    fn parse_mul(&mut self) -> Option<Expr> {
        let mut left = self.parse_unary()?;
        loop {
            let op = match self.peek_kind() {
                TokenKind::Star => BinaryOp::Mul,
                TokenKind::Slash => BinaryOp::Div,
                TokenKind::Percent => BinaryOp::Rem,
                _ => break,
            };
            self.bump();
            self.skip_newlines();
            let right = self.parse_unary()?;
            left = binary(op, left, right);
        }
        Some(left)
    }

    fn parse_unary(&mut self) -> Option<Expr> {
        if !self.enter_nesting() {
            return None;
        }
        let expr = self.parse_unary_inner();
        self.leave_nesting();
        expr
    }

    fn parse_unary_inner(&mut self) -> Option<Expr> {
        if self.check(&TokenKind::Minus) {
            let start = self.bump().span;
            let expr = self.parse_unary()?;
            return Some(Expr {
                span: start.merge(expr.span),
                kind: ExprKind::Unary {
                    op: UnaryOp::Neg,
                    expr: Box::new(expr),
                },
            });
        }
        if self.check(&TokenKind::Bang) {
            let start = self.bump().span;
            let expr = self.parse_unary()?;
            return Some(Expr {
                span: start.merge(expr.span),
                kind: ExprKind::Unary {
                    op: UnaryOp::Not,
                    expr: Box::new(expr),
                },
            });
        }
        self.parse_postfix()
    }

    fn parse_postfix(&mut self) -> Option<Expr> {
        let mut expr = self.parse_primary()?;
        loop {
            if self.check(&TokenKind::LParen) {
                expr = self.parse_call(expr, Vec::new())?;
            } else if self.check(&TokenKind::Lt) && self.looks_like_type_args() {
                let type_args = self.parse_type_args()?;
                if !self.check(&TokenKind::LParen) {
                    self.error(
                        self.peek_span(),
                        "E0150",
                        "type arguments must be followed by a call",
                        "write `name<Type>(...)`",
                    );
                    return None;
                }
                expr = self.parse_call(expr, type_args)?;
            } else if self.check(&TokenKind::Dot) {
                self.bump();
                let (name, span) =
                    self.expect_ident("E0151", "expected a field or method name after `.`")?;
                expr = Expr {
                    span: expr.span.merge(span),
                    kind: ExprKind::Field {
                        base: Box::new(expr),
                        name,
                    },
                };
            } else if self.check(&TokenKind::LBracket) {
                self.bump();
                let index = self.parse_expr()?;
                let end = self.expect(TokenKind::RBracket, "E0152", "expected `]` after index")?;
                expr = Expr {
                    span: expr.span.merge(end),
                    kind: ExprKind::Index {
                        base: Box::new(expr),
                        index: Box::new(index),
                    },
                };
            } else if self.check(&TokenKind::Question) {
                let q = self.bump().span;
                expr = Expr {
                    span: expr.span.merge(q),
                    kind: ExprKind::Try {
                        expr: Box::new(expr),
                    },
                };
            } else if self.allow_struct_lit
                && self.check(&TokenKind::LBrace)
                && self.looks_like_struct_lit(&expr)
            {
                expr = self.parse_struct_lit(expr)?;
            } else {
                break;
            }
        }
        Some(expr)
    }

    fn parse_call(&mut self, callee: Expr, type_args: Vec<Type>) -> Option<Expr> {
        self.expect(TokenKind::LParen, "E0153", "expected `(`")?;
        self.skip_newlines();
        let mut args = Vec::new();
        while !self.check(&TokenKind::RParen) && !self.at_eof() {
            let start = self.peek_span();
            let named = if let TokenKind::Ident(name) = self.peek_kind().clone() {
                if self.peek_next_kind() == TokenKind::Colon {
                    self.bump();
                    self.bump();
                    Some(name)
                } else {
                    None
                }
            } else {
                None
            };
            let value = self.parse_expr()?;
            args.push(Arg {
                name: named,
                span: start.merge(value.span),
                value,
            });
            self.skip_newlines();
            if self.check(&TokenKind::Comma) {
                self.bump();
                self.skip_newlines();
            } else {
                break;
            }
        }
        let end = self.expect(TokenKind::RParen, "E0154", "expected `)` after arguments")?;
        Some(Expr {
            span: callee.span.merge(end),
            kind: ExprKind::Call {
                callee: Box::new(callee),
                type_args,
                args,
            },
        })
    }

    fn parse_struct_lit(&mut self, callee: Expr) -> Option<Expr> {
        let name = match &callee.kind {
            ExprKind::Ident(n) => n.clone(),
            ExprKind::Field { base, name } => {
                if let ExprKind::Ident(module) = &base.kind {
                    format!("{module}.{name}")
                } else {
                    self.error(
                        callee.span,
                        "E0155",
                        "struct literal needs a type name",
                        "write `Type { field: value }`",
                    );
                    return None;
                }
            }
            _ => {
                self.error(
                    callee.span,
                    "E0155",
                    "struct literal needs a type name",
                    "write `Type { field: value }`",
                );
                return None;
            }
        };
        self.bump(); // {
        self.skip_newlines();
        let mut fields = Vec::new();
        while !self.check(&TokenKind::RBrace) && !self.at_eof() {
            let (fname, _) =
                self.expect_ident("E0156", "expected a field name in struct literal")?;
            self.expect(
                TokenKind::Colon,
                "E0157",
                "expected `:` after struct field name",
            )?;
            let value = self.parse_expr()?;
            fields.push((fname, value));
            self.skip_newlines();
            if self.check(&TokenKind::Comma) {
                self.bump();
                self.skip_newlines();
            } else {
                break;
            }
        }
        let end = self.expect(
            TokenKind::RBrace,
            "E0158",
            "expected `}` to close struct literal",
        )?;
        Some(Expr {
            span: callee.span.merge(end),
            kind: ExprKind::StructLit { name, fields },
        })
    }

    fn parse_primary(&mut self) -> Option<Expr> {
        self.skip_newlines();
        let tok = self.peek().clone();
        match tok.kind {
            TokenKind::Int(v) => {
                self.bump();
                Some(Expr {
                    kind: ExprKind::Int(v),
                    span: tok.span,
                })
            }
            TokenKind::Float(v, raw) => {
                self.bump();
                Some(Expr {
                    kind: ExprKind::Float(v, raw),
                    span: tok.span,
                })
            }
            TokenKind::True => {
                self.bump();
                Some(Expr {
                    kind: ExprKind::Bool(true),
                    span: tok.span,
                })
            }
            TokenKind::False => {
                self.bump();
                Some(Expr {
                    kind: ExprKind::Bool(false),
                    span: tok.span,
                })
            }
            TokenKind::Str(v) => {
                self.bump();
                Some(Expr {
                    kind: ExprKind::Str(v),
                    span: tok.span,
                })
            }
            TokenKind::Duration { amount, unit } => {
                self.bump();
                Some(Expr {
                    kind: ExprKind::Duration { amount, unit },
                    span: tok.span,
                })
            }
            TokenKind::Ident(name) => {
                self.bump();
                Some(Expr {
                    kind: ExprKind::Ident(name),
                    span: tok.span,
                })
            }
            TokenKind::LParen => {
                self.bump();
                let expr = self.parse_expr()?;
                let end = self.expect(TokenKind::RParen, "E0159", "expected `)`")?;
                Some(Expr {
                    span: tok.span.merge(end),
                    kind: ExprKind::Group(Box::new(expr)),
                })
            }
            TokenKind::LBracket => {
                self.bump();
                self.skip_newlines();
                let mut items = Vec::new();
                while !self.check(&TokenKind::RBracket) && !self.at_eof() {
                    items.push(self.parse_expr()?);
                    self.skip_newlines();
                    if self.check(&TokenKind::Comma) {
                        self.bump();
                        self.skip_newlines();
                    } else {
                        break;
                    }
                }
                let end =
                    self.expect(TokenKind::RBracket, "E0160", "expected `]` to close list")?;
                Some(Expr {
                    span: tok.span.merge(end),
                    kind: ExprKind::List(items),
                })
            }
            TokenKind::LBrace => {
                self.bump();
                self.skip_newlines();
                let mut entries = Vec::new();
                while !self.check(&TokenKind::RBrace) && !self.at_eof() {
                    let key = self.parse_expr()?;
                    self.expect(TokenKind::Colon, "E0161", "expected `:` in map literal")?;
                    let value = self.parse_expr()?;
                    entries.push((key, value));
                    self.skip_newlines();
                    if self.check(&TokenKind::Comma) {
                        self.bump();
                        self.skip_newlines();
                    } else {
                        break;
                    }
                }
                let end = self.expect(TokenKind::RBrace, "E0162", "expected `}` to close map")?;
                Some(Expr {
                    span: tok.span.merge(end),
                    kind: ExprKind::Map(entries),
                })
            }
            TokenKind::Match => {
                self.error(
                    tok.span,
                    "E0163",
                    "`match` is a statement, not an expression",
                    "declare a typed mutable binding (e.g. `var n: i64 = 0`) before a standalone match, then assign to it in each arm",
                );
                // Recover by consuming the whole match. The diagnostic prevents
                // type checking or code generation of this placeholder.
                let stmt = self.parse_match()?;
                Some(Expr {
                    kind: ExprKind::Int(0),
                    span: stmt_span(&stmt),
                })
            }
            _ => {
                self.error(
                    tok.span,
                    "E0163",
                    "expected an expression",
                    "write a literal, name, call, list, map, or struct literal",
                );
                None
            }
        }
    }

    fn parse_type_args(&mut self) -> Option<Vec<Type>> {
        self.expect(TokenKind::Lt, "E0164", "expected `<`")?;
        let mut args = Vec::new();
        self.skip_newlines();
        while !self.check(&TokenKind::Gt) && !self.at_eof() {
            args.push(self.parse_type()?);
            self.skip_newlines();
            if self.check(&TokenKind::Comma) {
                self.bump();
                self.skip_newlines();
            } else {
                break;
            }
        }
        self.expect(TokenKind::Gt, "E0165", "expected `>` after type arguments")?;
        Some(args)
    }

    fn looks_like_type_args(&self) -> bool {
        // `name<Type>(` or `name<[T]>(` — not a comparison.
        let mut i = self.index + 1;
        let mut depth = 1;
        while i < self.tokens.len() && depth > 0 {
            match &self.tokens[i].kind {
                TokenKind::Lt => depth += 1,
                TokenKind::Gt => depth -= 1,
                TokenKind::Newline | TokenKind::Eof => return false,
                TokenKind::EqEq => return false,
                _ => {}
            }
            i += 1;
        }
        depth == 0 && matches!(self.tokens.get(i).map(|t| &t.kind), Some(TokenKind::LParen))
    }

    fn looks_like_struct_lit(&self, expr: &Expr) -> bool {
        matches!(expr.kind, ExprKind::Ident(_) | ExprKind::Field { .. })
            && matches!(
                self.peek_next_kind_after_lbrace(),
                Some(TokenKind::Ident(_)) | Some(TokenKind::RBrace)
            )
    }

    fn peek_next_kind_after_lbrace(&self) -> Option<TokenKind> {
        let mut i = self.index + 1;
        while i < self.tokens.len() {
            match &self.tokens[i].kind {
                TokenKind::Newline => i += 1,
                other => return Some(other.clone()),
            }
        }
        None
    }

    fn recover_item(&mut self) {
        while !self.at_eof()
            && !matches!(
                self.peek_kind(),
                TokenKind::Struct | TokenKind::Enum | TokenKind::Fn
            )
        {
            self.bump();
        }
    }

    fn recover_stmt(&mut self) {
        while !self.at_eof()
            && !matches!(
                self.peek_kind(),
                TokenKind::Newline | TokenKind::RBrace | TokenKind::Eof
            )
        {
            self.bump();
        }
    }

    fn skip_newlines(&mut self) {
        while self.check(&TokenKind::Newline) {
            self.bump();
        }
    }

    fn at_stmt_end(&self) -> bool {
        matches!(
            self.peek_kind(),
            TokenKind::Newline | TokenKind::RBrace | TokenKind::Eof
        )
    }

    fn expect(&mut self, kind: TokenKind, code: &'static str, message: &str) -> Option<Span> {
        if self.check(&kind) {
            Some(self.bump().span)
        } else {
            self.error(
                self.peek_span(),
                code,
                message,
                format!("insert `{}`", token_text(&kind)),
            );
            None
        }
    }

    fn expect_ident(&mut self, code: &'static str, message: &str) -> Option<(String, Span)> {
        match self.peek_kind().clone() {
            TokenKind::Ident(name) => {
                let span = self.bump().span;
                Some((name, span))
            }
            _ => {
                self.error(self.peek_span(), code, message, "write an identifier here");
                None
            }
        }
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

    fn check(&self, kind: &TokenKind) -> bool {
        std::mem::discriminant(self.peek_kind()) == std::mem::discriminant(kind)
            && match (self.peek_kind(), kind) {
                (TokenKind::Ident(a), TokenKind::Ident(b)) if !b.is_empty() => a == b,
                _ => true,
            }
    }

    fn peek(&self) -> &Token {
        self.tokens
            .get(self.index)
            .unwrap_or_else(|| self.tokens.last().unwrap())
    }

    fn peek_kind(&self) -> &TokenKind {
        &self.peek().kind
    }

    fn peek_next_kind(&self) -> TokenKind {
        self.tokens
            .get(self.index + 1)
            .map(|t| t.kind.clone())
            .unwrap_or(TokenKind::Eof)
    }

    fn peek_span(&self) -> Span {
        self.peek().span
    }

    fn prev_span(&self) -> Span {
        self.tokens
            .get(self.index.saturating_sub(1))
            .map(|t| t.span)
            .unwrap_or_else(Span::dummy)
    }

    fn bump(&mut self) -> Token {
        let tok = self.peek().clone();
        if !self.at_eof() {
            self.index += 1;
        }
        tok
    }

    fn at_eof(&self) -> bool {
        matches!(self.peek_kind(), TokenKind::Eof)
    }
}

fn binary(op: BinaryOp, left: Expr, right: Expr) -> Expr {
    Expr {
        span: left.span.merge(right.span),
        kind: ExprKind::Binary {
            op,
            left: Box::new(left),
            right: Box::new(right),
        },
    }
}

fn stmt_span(stmt: &Stmt) -> Span {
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

fn pattern_span(pattern: &Pattern) -> Span {
    match pattern {
        Pattern::Wildcard { span } | Pattern::Bool { span, .. } | Pattern::Variant { span, .. } => {
            *span
        }
    }
}

fn token_text(kind: &TokenKind) -> &'static str {
    match kind {
        TokenKind::LParen => "(",
        TokenKind::RParen => ")",
        TokenKind::LBrace => "{",
        TokenKind::RBrace => "}",
        TokenKind::LBracket => "[",
        TokenKind::RBracket => "]",
        TokenKind::Comma => ",",
        TokenKind::Colon => ":",
        TokenKind::Dot => ".",
        TokenKind::DotDot => "..",
        TokenKind::Arrow => "->",
        TokenKind::Question => "?",
        TokenKind::Bang => "!",
        TokenKind::Plus => "+",
        TokenKind::Minus => "-",
        TokenKind::Star => "*",
        TokenKind::Slash => "/",
        TokenKind::Percent => "%",
        TokenKind::Eq => "=",
        TokenKind::EqEq => "==",
        TokenKind::BangEq => "!=",
        TokenKind::Lt => "<",
        TokenKind::LtEq => "<=",
        TokenKind::Gt => ">",
        TokenKind::GtEq => ">=",
        TokenKind::AmpAmp => "&&",
        TokenKind::PipePipe => "||",
        TokenKind::Let => "let",
        TokenKind::Var => "var",
        TokenKind::Fn => "fn",
        TokenKind::Struct => "struct",
        TokenKind::Enum => "enum",
        TokenKind::Match => "match",
        TokenKind::For => "for",
        TokenKind::In => "in",
        TokenKind::Where => "where",
        TokenKind::If => "if",
        TokenKind::Else => "else",
        TokenKind::While => "while",
        TokenKind::Break => "break",
        TokenKind::Continue => "continue",
        TokenKind::Return => "return",
        TokenKind::True => "true",
        TokenKind::False => "false",
        TokenKind::Newline => "newline",
        TokenKind::Eof => "end of file",
        TokenKind::Ident(_) => "identifier",
        TokenKind::Int(_) => "integer",
        TokenKind::Float(_, _) => "float",
        TokenKind::Str(_) => "string",
        TokenKind::Duration { .. } => "duration",
    }
}

fn arm_body_span(body: &ArmBody) -> Span {
    match body {
        ArmBody::Expr(e) => e.span,
        ArmBody::Block(b) => b.span,
        ArmBody::Stmt(s) => stmt_span(s),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::lexer::lex;

    fn parse_ok(source: &str) -> Program {
        let lexed = lex("t.rodeo", source);
        assert!(
            lexed.diagnostics.is_empty(),
            "lex errors: {:?}",
            lexed.diagnostics
        );
        let parsed = parse("t.rodeo", lexed.tokens);
        assert!(
            parsed.diagnostics.is_empty(),
            "parse errors: {:?}",
            parsed.diagnostics
        );
        parsed.program
    }

    #[test]
    fn parse_repl_accepts_stmt_and_item() {
        let lexed = lex("t.rodeo", "let n: i64 = 42");
        let parsed = parse_repl("t.rodeo", lexed.tokens);
        assert!(parsed.diagnostics.is_empty(), "{:?}", parsed.diagnostics);
        match parsed.input {
            ReplInput::Stmt(Stmt::Let { name, .. }) => assert_eq!(name, "n"),
            other => panic!("expected let, got {other:?}"),
        }

        let lexed = lex(
            "t.rodeo",
            "fn add(a: i64, b: i64) -> i64 {\n    return a + b\n}",
        );
        let parsed = parse_repl("t.rodeo", lexed.tokens);
        assert!(parsed.diagnostics.is_empty(), "{:?}", parsed.diagnostics);
        match parsed.input {
            ReplInput::Item(Item::Fn(f)) => assert_eq!(f.name, "add"),
            other => panic!("expected fn, got {other:?}"),
        }
    }

    #[test]
    fn repl_needs_more_when_braces_are_open() {
        assert!(repl_needs_more("fn add(a: i64, b: i64) -> i64 {"));
        assert!(repl_needs_more("if true {"));
        assert!(!repl_needs_more("let n: i64 = 42"));
        assert!(repl_needs_more("1 +"));
    }

    #[test]
    fn parses_hello_main() {
        let program = parse_ok("fn main() -> !void {\n    print(\"hello\")\n}\n");
        assert_eq!(program.items.len(), 1);
        match &program.items[0] {
            Item::Fn(f) => {
                assert_eq!(f.name, "main");
                assert_eq!(f.body.stmts.len(), 1);
            }
            _ => panic!("expected fn"),
        }
    }

    #[test]
    fn parses_struct_enum_and_literal() {
        let program = parse_ok(
            "struct Repo { name: str, stars: i64 }\nenum Status { Ready, Failed(msg: str) }\nfn main() -> void {\n    let r: Repo = Repo { name: \"rodeo\", stars: 1 }\n}\n",
        );
        assert_eq!(program.items.len(), 3);
    }

    #[test]
    fn parses_for_where_and_match() {
        parse_ok(
            "fn main() -> !void {\n    for repo: Repo in repos where repo.stars > 10 {\n        print(repo.name)\n    }\n    match http.get(url) {\n        Ok(value: http.Response) => print(value.body),\n        Err(error: Error) => print(error.msg),\n    }\n}\n",
        );
    }

    #[test]
    fn parses_generic_call_and_result_type() {
        parse_ok("fn load(s: str) -> !User {\n    return json.parse<User>(s)?\n}\n");
    }

    #[test]
    fn missing_binding_type_names_the_fix() {
        let lexed = lex("t.rodeo", "fn main() -> void {\n    let n = 1\n}\n");
        let parsed = parse("t.rodeo", lexed.tokens);
        assert!(!parsed.diagnostics.is_empty());
        assert!(parsed
            .diagnostics
            .iter()
            .any(|d| d.fix.contains("explicit type") || d.message.contains("missing type")));
    }

    #[test]
    fn bad_input_does_not_panic() {
        let lexed = lex("t.rodeo", "fn {{{ ???");
        let parsed = parse("t.rodeo", lexed.tokens);
        assert!(!parsed.diagnostics.is_empty() || !lexed.diagnostics.is_empty());
    }

    #[test]
    fn long_else_if_chain_parses() {
        let mut src = String::from("fn main() -> void {\n    if false {\n    }");
        for _ in 0..3000 {
            src.push_str(" else if false {\n    }");
        }
        src.push_str("\n}\n");
        let program = parse_ok(&src);
        match &program.items[0] {
            Item::Fn(f) => {
                let mut stmt = &f.body.stmts[0];
                let mut n = 0;
                while let Stmt::If {
                    else_branch: Some(ElseBranch::ElseIf(next)),
                    ..
                } = stmt
                {
                    n += 1;
                    stmt = next;
                }
                assert_eq!(n, 3000);
            }
            _ => panic!("expected fn"),
        }
    }
}
