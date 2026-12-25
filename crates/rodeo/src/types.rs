use std::fmt;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Ty {
    I64,
    F64,
    Bool,
    Str,
    Void,
    Duration,
    Error,
    List(Box<Ty>),
    Map(Box<Ty>, Box<Ty>),
    Result(Box<Ty>),
    Struct(String),
    Enum(String),
    Handle(Box<Ty>),
    Fn { params: Vec<Ty>, ret: Box<Ty> },
    Unknown,
}

impl Ty {
    pub fn is_result(&self) -> bool {
        matches!(self, Ty::Result(_))
    }

    pub fn result_inner(&self) -> Option<&Ty> {
        match self {
            Ty::Result(t) => Some(t),
            _ => None,
        }
    }

    pub fn is_numeric(&self) -> bool {
        matches!(self, Ty::I64 | Ty::F64)
    }

    pub fn is_comparable(&self) -> bool {
        matches!(
            self,
            Ty::I64 | Ty::F64 | Ty::Bool | Ty::Str | Ty::Duration | Ty::Unknown
        )
    }
}

impl fmt::Display for Ty {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Ty::I64 => write!(f, "i64"),
            Ty::F64 => write!(f, "f64"),
            Ty::Bool => write!(f, "bool"),
            Ty::Str => write!(f, "str"),
            Ty::Void => write!(f, "void"),
            Ty::Duration => write!(f, "Duration"),
            Ty::Error => write!(f, "Error"),
            Ty::List(t) => write!(f, "[{t}]"),
            Ty::Map(k, v) => write!(f, "{{{k}: {v}}}"),
            Ty::Result(t) => write!(f, "!{t}"),
            Ty::Struct(n) | Ty::Enum(n) => write!(f, "{n}"),
            Ty::Handle(t) if matches!(**t, Ty::Unknown) => write!(f, "task.Handle"),
            Ty::Handle(t) => write!(f, "task.Handle<{t}>"),
            Ty::Fn { params, ret } => {
                write!(f, "fn(")?;
                for (i, p) in params.iter().enumerate() {
                    if i > 0 {
                        write!(f, ", ")?;
                    }
                    write!(f, "{p}")?;
                }
                write!(f, ") -> {ret}")
            }
            Ty::Unknown => write!(f, "unknown"),
        }
    }
}
