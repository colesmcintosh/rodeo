use crate::diag::Diagnostic;
use crate::span::Span;

#[derive(Debug, Clone, PartialEq)]
pub enum TokenKind {
    Ident(String),
    Int(i64),
    Float(f64, String),
    Str(String),
    Duration { amount: i64, unit: DurationUnit },
    Let,
    Var,
    Fn,
    Struct,
    Enum,
    Match,
    For,
    In,
    Where,
    If,
    Else,
    While,
    Break,
    Continue,
    Return,
    True,
    False,
    LParen,
    RParen,
    LBrace,
    RBrace,
    LBracket,
    RBracket,
    Comma,
    Colon,
    Dot,
    DotDot,
    Arrow,
    Question,
    Bang,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Eq,
    EqEq,
    BangEq,
    Lt,
    LtEq,
    Gt,
    GtEq,
    AmpAmp,
    PipePipe,
    Newline,
    Eof,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum DurationUnit {
    Ms,
    S,
    M,
    H,
}

impl DurationUnit {
    pub fn as_str(self) -> &'static str {
        match self {
            DurationUnit::Ms => "ms",
            DurationUnit::S => "s",
            DurationUnit::M => "m",
            DurationUnit::H => "h",
        }
    }

    pub fn millis(self, amount: i64) -> Option<i64> {
        let mul = match self {
            DurationUnit::Ms => 1,
            DurationUnit::S => 1_000,
            DurationUnit::M => 60_000,
            DurationUnit::H => 3_600_000,
        };
        amount.checked_mul(mul)
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct Token {
    pub kind: TokenKind,
    pub span: Span,
}

pub struct LexOutput {
    pub tokens: Vec<Token>,
    pub diagnostics: Vec<Diagnostic>,
}

pub fn lex(file: &str, source: &str) -> LexOutput {
    Lexer {
        file: file.to_string(),
        chars: source.chars().collect(),
        index: 0,
        line: 1,
        col: 1,
        tokens: Vec::new(),
        diagnostics: Vec::new(),
    }
    .run()
}

struct Lexer {
    file: String,
    chars: Vec<char>,
    index: usize,
    line: u32,
    col: u32,
    tokens: Vec<Token>,
    diagnostics: Vec<Diagnostic>,
}

impl Lexer {
    fn run(mut self) -> LexOutput {
        while !self.at_end() {
            self.skip_space_and_comments();
            if self.at_end() {
                break;
            }
            self.lex_token();
        }
        let span = self.span_here();
        self.tokens.push(Token {
            kind: TokenKind::Eof,
            span,
        });
        LexOutput {
            tokens: self.tokens,
            diagnostics: self.diagnostics,
        }
    }

    fn lex_token(&mut self) {
        let c = self.peek();
        match c {
            '\n' => {
                let start = self.mark();
                self.bump();
                self.push(TokenKind::Newline, start);
            }
            '(' => self.single(TokenKind::LParen),
            ')' => self.single(TokenKind::RParen),
            '{' => self.single(TokenKind::LBrace),
            '}' => self.single(TokenKind::RBrace),
            '[' => self.single(TokenKind::LBracket),
            ']' => self.single(TokenKind::RBracket),
            ',' => self.single(TokenKind::Comma),
            ':' => self.single(TokenKind::Colon),
            '?' => self.single(TokenKind::Question),
            '+' => self.single(TokenKind::Plus),
            '*' => self.single(TokenKind::Star),
            '%' => self.single(TokenKind::Percent),
            '.' => {
                let start = self.mark();
                self.bump();
                if self.peek() == '.' {
                    self.bump();
                    self.push(TokenKind::DotDot, start);
                } else {
                    self.push(TokenKind::Dot, start);
                }
            }
            '-' => {
                let start = self.mark();
                self.bump();
                if self.peek() == '>' {
                    self.bump();
                    self.push(TokenKind::Arrow, start);
                } else {
                    self.push(TokenKind::Minus, start);
                }
            }
            '/' => self.single(TokenKind::Slash),
            '!' => {
                let start = self.mark();
                self.bump();
                if self.peek() == '=' {
                    self.bump();
                    self.push(TokenKind::BangEq, start);
                } else {
                    self.push(TokenKind::Bang, start);
                }
            }
            '=' => {
                let start = self.mark();
                self.bump();
                if self.peek() == '=' {
                    self.bump();
                    self.push(TokenKind::EqEq, start);
                } else {
                    self.push(TokenKind::Eq, start);
                }
            }
            '<' => {
                let start = self.mark();
                self.bump();
                if self.peek() == '=' {
                    self.bump();
                    self.push(TokenKind::LtEq, start);
                } else {
                    self.push(TokenKind::Lt, start);
                }
            }
            '>' => {
                let start = self.mark();
                self.bump();
                if self.peek() == '=' {
                    self.bump();
                    self.push(TokenKind::GtEq, start);
                } else {
                    self.push(TokenKind::Gt, start);
                }
            }
            '&' => {
                let start = self.mark();
                self.bump();
                if self.peek() == '&' {
                    self.bump();
                    self.push(TokenKind::AmpAmp, start);
                } else {
                    self.error(start, "E0002", "unexpected `&`", "use `&&` for logical and");
                }
            }
            '|' => {
                let start = self.mark();
                self.bump();
                if self.peek() == '|' {
                    self.bump();
                    self.push(TokenKind::PipePipe, start);
                } else {
                    self.error(
                        start,
                        "E0002",
                        "unexpected `|`",
                        "use `||` for logical or; closures are not in Rodeo",
                    );
                }
            }
            ';' => {
                let start = self.mark();
                self.bump();
                self.error(
                    start,
                    "E0003",
                    "semicolons are not used in Rodeo",
                    "delete the `;`",
                );
            }
            '"' => self.lex_string(),
            c if c.is_ascii_digit() => self.lex_number(),
            c if is_ident_start(c) => self.lex_ident(),
            other => {
                let start = self.mark();
                self.bump();
                self.error(
                    start,
                    "E0001",
                    format!("unexpected character `{other}`"),
                    "delete this character or replace it with a valid Rodeo token",
                );
            }
        }
    }

    fn lex_ident(&mut self) {
        let start = self.mark();
        let mut s = String::new();
        while is_ident_continue(self.peek()) {
            s.push(self.peek());
            self.bump();
        }
        let kind = match s.as_str() {
            "let" => TokenKind::Let,
            "var" => TokenKind::Var,
            "fn" => TokenKind::Fn,
            "struct" => TokenKind::Struct,
            "enum" => TokenKind::Enum,
            "match" => TokenKind::Match,
            "for" => TokenKind::For,
            "in" => TokenKind::In,
            "where" => TokenKind::Where,
            "if" => TokenKind::If,
            "else" => TokenKind::Else,
            "while" => TokenKind::While,
            "break" => TokenKind::Break,
            "continue" => TokenKind::Continue,
            "return" => TokenKind::Return,
            "true" => TokenKind::True,
            "false" => TokenKind::False,
            _ => TokenKind::Ident(s),
        };
        self.push(kind, start);
    }

    fn lex_number(&mut self) {
        let start = self.mark();
        let mut raw = String::new();
        while self.peek().is_ascii_digit() {
            raw.push(self.peek());
            self.bump();
        }

        if self.peek() == '.' && self.peek_next().is_ascii_digit() {
            raw.push('.');
            self.bump();
            while self.peek().is_ascii_digit() {
                raw.push(self.peek());
                self.bump();
            }
            match raw.parse::<f64>() {
                Ok(v) => self.push(TokenKind::Float(v, raw), start),
                Err(_) => self.error(
                    start,
                    "E0004",
                    format!("invalid float literal `{raw}`"),
                    "write a float like `1.0` or `0.5`",
                ),
            }
            return;
        }

        if self.peek() == '.' && !self.peek_next().is_ascii_digit() && self.peek_next() != '.' {
            self.bump();
            self.error(
                start,
                "E0004",
                "float literals need digits after the decimal point",
                "write `1.0` instead of `1.`",
            );
            return;
        }

        let unit = if self.starts_with("ms") {
            Some(DurationUnit::Ms)
        } else if self.peek() == 's' && !is_ident_continue(self.peek_next()) {
            Some(DurationUnit::S)
        } else if self.peek() == 'm' && !is_ident_continue(self.peek_next()) {
            Some(DurationUnit::M)
        } else if self.peek() == 'h' && !is_ident_continue(self.peek_next()) {
            Some(DurationUnit::H)
        } else {
            None
        };

        if let Some(unit) = unit {
            if unit == DurationUnit::Ms {
                self.bump();
                self.bump();
            } else {
                self.bump();
            }
            match raw.parse::<i64>() {
                Ok(amount) => {
                    if unit.millis(amount).is_none() {
                        self.error(
                            start,
                            "E0005",
                            "duration literal is too large",
                            "use a smaller duration",
                        );
                    } else {
                        self.push(TokenKind::Duration { amount, unit }, start);
                    }
                }
                Err(_) => self.error(
                    start,
                    "E0004",
                    format!("invalid duration literal `{raw}`"),
                    "write a duration like `5s` or `200ms`",
                ),
            }
            return;
        }

        match raw.parse::<i64>() {
            Ok(v) => self.push(TokenKind::Int(v), start),
            Err(_) => self.error(
                start,
                "E0004",
                format!("integer literal `{raw}` does not fit in i64"),
                "use a smaller integer that fits in i64",
            ),
        }
    }

    fn lex_string(&mut self) {
        let start = self.mark();
        self.bump(); // opening quote
        let mut value = String::new();
        let mut interp = 0i32;
        while !self.at_end() {
            let c = self.peek();
            if c == '"' && interp == 0 {
                self.bump();
                self.push(TokenKind::Str(value), start);
                return;
            }
            if c == '{' {
                interp += 1;
                value.push(c);
                self.bump();
                continue;
            }
            if c == '}' && interp > 0 {
                interp -= 1;
                value.push(c);
                self.bump();
                continue;
            }
            if c == '\n' {
                self.error(
                    start,
                    "E0006",
                    "unterminated string literal",
                    "close the string with `\"` before the end of the line",
                );
                return;
            }
            if c == '\\' {
                self.bump();
                if self.at_end() {
                    break;
                }
                match self.peek() {
                    '\\' => value.push('\\'),
                    '"' => value.push('"'),
                    'n' => value.push('\n'),
                    't' => value.push('\t'),
                    'r' => value.push('\r'),
                    '{' => value.push('\u{1}'),
                    '}' => value.push('\u{2}'),
                    other => {
                        let err_at = self.mark();
                        self.error(
                            err_at,
                            "E0007",
                            format!("unknown string escape `\\{other}`"),
                            "use one of \\\\ \\\" \\n \\t \\r \\{ \\}",
                        );
                        value.push(other);
                    }
                }
                self.bump();
                continue;
            }
            value.push(c);
            self.bump();
        }
        self.error(
            start,
            "E0006",
            "unterminated string literal",
            "close the string with `\"`",
        );
    }

    fn skip_space_and_comments(&mut self) {
        loop {
            match self.peek() {
                ' ' | '\t' | '\r' => {
                    self.bump();
                }
                '/' if self.peek_next() == '/' => {
                    while !self.at_end() && self.peek() != '\n' {
                        self.bump();
                    }
                }
                _ => break,
            }
        }
    }

    fn single(&mut self, kind: TokenKind) {
        let start = self.mark();
        self.bump();
        self.push(kind, start);
    }

    fn push(&mut self, kind: TokenKind, start: Mark) {
        self.tokens.push(Token {
            kind,
            span: self.span_from(start),
        });
    }

    fn error(
        &mut self,
        start: Mark,
        code: &'static str,
        message: impl Into<String>,
        fix: impl Into<String>,
    ) {
        self.diagnostics.push(Diagnostic::error(
            code,
            self.file.clone(),
            self.span_from(start),
            message,
            fix,
        ));
    }

    fn starts_with(&self, s: &str) -> bool {
        s.chars()
            .enumerate()
            .all(|(i, c)| self.chars.get(self.index + i) == Some(&c))
    }

    fn peek(&self) -> char {
        self.chars.get(self.index).copied().unwrap_or('\0')
    }

    fn peek_next(&self) -> char {
        self.chars.get(self.index + 1).copied().unwrap_or('\0')
    }

    fn at_end(&self) -> bool {
        self.index >= self.chars.len()
    }

    fn bump(&mut self) {
        if self.at_end() {
            return;
        }
        let c = self.chars[self.index];
        self.index += 1;
        if c == '\n' {
            self.line += 1;
            self.col = 1;
        } else {
            self.col += 1;
        }
    }

    fn mark(&self) -> Mark {
        Mark {
            index: self.index,
            line: self.line,
            col: self.col,
        }
    }

    fn span_here(&self) -> Span {
        Span {
            start: self.index,
            end: self.index,
            start_line: self.line,
            start_col: self.col,
            end_line: self.line,
            end_col: self.col,
        }
    }

    fn span_from(&self, start: Mark) -> Span {
        Span {
            start: start.index,
            end: self.index,
            start_line: start.line,
            start_col: start.col,
            end_line: self.line,
            end_col: self.col,
        }
    }
}

#[derive(Clone, Copy)]
struct Mark {
    index: usize,
    line: u32,
    col: u32,
}

fn is_ident_start(c: char) -> bool {
    c.is_ascii_alphabetic() || c == '_'
}

fn is_ident_continue(c: char) -> bool {
    c.is_ascii_alphanumeric() || c == '_'
}

#[cfg(test)]
mod tests {
    use super::*;

    fn kinds(source: &str) -> Vec<TokenKind> {
        let out = lex("t.rodeo", source);
        assert!(
            out.diagnostics.is_empty(),
            "unexpected diagnostics: {:?}",
            out.diagnostics
        );
        out.tokens.into_iter().map(|t| t.kind).collect()
    }

    #[test]
    fn lexes_bindings_and_types() {
        let k = kinds("let n: i64 = 42\n");
        assert_eq!(
            k,
            vec![
                TokenKind::Let,
                TokenKind::Ident("n".into()),
                TokenKind::Colon,
                TokenKind::Ident("i64".into()),
                TokenKind::Eq,
                TokenKind::Int(42),
                TokenKind::Newline,
                TokenKind::Eof,
            ]
        );
    }

    #[test]
    fn lexes_duration_and_float() {
        let k = kinds("5s 200ms 2m 1h 0.5");
        assert_eq!(
            k,
            vec![
                TokenKind::Duration {
                    amount: 5,
                    unit: DurationUnit::S
                },
                TokenKind::Duration {
                    amount: 200,
                    unit: DurationUnit::Ms
                },
                TokenKind::Duration {
                    amount: 2,
                    unit: DurationUnit::M
                },
                TokenKind::Duration {
                    amount: 1,
                    unit: DurationUnit::H
                },
                TokenKind::Float(0.5, "0.5".into()),
                TokenKind::Eof,
            ]
        );
    }

    #[test]
    fn lexes_string_escapes_and_braces() {
        let k = kinds(r#""hi\n\{name\}""#);
        assert_eq!(k[0], TokenKind::Str("hi\n\u{1}name\u{2}".into()));
    }

    #[test]
    fn semicolon_is_diagnostic_with_fix() {
        let out = lex("t.rodeo", "let n: i64 = 1;\n");
        assert_eq!(out.diagnostics.len(), 1);
        assert_eq!(out.diagnostics[0].code, "E0003");
        assert!(out.diagnostics[0].fix.contains("delete"));
    }

    #[test]
    fn unterminated_string_does_not_panic() {
        let out = lex("t.rodeo", "\"oops");
        assert!(!out.diagnostics.is_empty());
        assert_eq!(out.tokens.last().unwrap().kind, TokenKind::Eof);
    }

    #[test]
    fn comments_are_skipped() {
        let k = kinds("let n: i64 = 1 // hi\n");
        assert!(k.contains(&TokenKind::Int(1)));
        assert!(!k
            .iter()
            .any(|t| matches!(t, TokenKind::Ident(s) if s == "hi")));
    }

    #[test]
    fn keywords_and_operators() {
        let k = kinds("fn main() -> !void { return true && false || 1 != 2 }");
        assert!(k.contains(&TokenKind::Fn));
        assert!(k.contains(&TokenKind::Arrow));
        assert!(k.contains(&TokenKind::Bang));
        assert!(k.contains(&TokenKind::AmpAmp));
        assert!(k.contains(&TokenKind::PipePipe));
        assert!(k.contains(&TokenKind::BangEq));
    }
}
