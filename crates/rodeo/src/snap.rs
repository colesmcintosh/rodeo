//! REPL snapshot decoder and Rodeo literal reconstruction.

use crate::ast::Item;
use crate::types::Ty;

#[derive(Debug, Clone)]
pub enum SnapVal {
    Void,
    I64(i64),
    F64(f64),
    Bool(bool),
    Str(String),
    Dur(i64),
    List(Vec<SnapVal>),
    Map(Vec<(SnapKey, SnapVal)>),
    Struct {
        name: String,
        fields: Vec<(String, SnapVal)>,
    },
    Enum {
        name: String,
        fields: Vec<(String, SnapVal)>,
    },
    Ok(Box<SnapVal>),
    Err(Box<SnapVal>),
    Other,
}

#[derive(Debug, Clone)]
pub enum SnapKey {
    Str(String),
    I64(i64),
}

pub fn read_snapshot(bytes: &[u8]) -> Result<Vec<(String, SnapVal)>, String> {
    let mut cur = Cursor { bytes, i: 0 };
    let magic = cur.take(4)?;
    if magic != b"RDSN" {
        return Err("bad snapshot magic".into());
    }
    let n = cur.u32()? as usize;
    let mut out = Vec::new();
    for _ in 0..n {
        let name = cur.string()?;
        let val = cur.val()?;
        out.push((name, val));
    }
    Ok(out)
}

pub fn literal_of(val: &SnapVal, ty: &Ty, items: &[Item]) -> Result<String, String> {
    match (val, ty) {
        (SnapVal::I64(v), Ty::I64) => Ok(v.to_string()),
        (SnapVal::F64(v), Ty::F64) => Ok(fmt_f64(*v)),
        (SnapVal::Bool(v), Ty::Bool) => Ok(if *v { "true".into() } else { "false".into() }),
        (SnapVal::Str(v), Ty::Str) => Ok(quote(v)),
        (SnapVal::Dur(ms), Ty::Duration) => Ok(format!("{ms}ms")),
        (SnapVal::List(items_v), Ty::List(inner)) => {
            let mut parts = Vec::new();
            for item in items_v {
                parts.push(literal_of(item, inner, items)?);
            }
            Ok(format!("[{}]", parts.join(", ")))
        }
        (SnapVal::Map(entries), Ty::Map(k, v)) => {
            let mut parts = Vec::new();
            for (key, val) in entries {
                let ks = match (key, k.as_ref()) {
                    (SnapKey::Str(s), Ty::Str) => quote(s),
                    (SnapKey::I64(n), Ty::I64) => n.to_string(),
                    _ => return Err("map key type mismatch in snapshot".into()),
                };
                parts.push(format!("{ks}: {}", literal_of(val, v, items)?));
            }
            Ok(format!("{{{}}}", parts.join(", ")))
        }
        (SnapVal::Struct { name, fields }, Ty::Struct(_) | Ty::Error) => {
            let expect = match ty {
                Ty::Error => "Error",
                Ty::Struct(n) => n.as_str(),
                _ => "Error",
            };
            let _ = name;
            let mut parts = Vec::new();
            for (fname, fval) in fields {
                let fty = field_ty(expect, fname, items);
                parts.push(format!("{fname}: {}", literal_of(fval, &fty, items)?));
            }
            Ok(format!("{expect} {{ {} }}", parts.join(", ")))
        }
        (SnapVal::Enum { name, fields }, Ty::Enum(en)) => enum_literal(en, name, fields, items),
        (SnapVal::Ok(inner), Ty::Result(t)) => {
            Ok(format!("Ok(value: {})", literal_of(inner, t, items)?))
        }
        (SnapVal::Err(inner), Ty::Result(_)) => Ok(format!(
            "Err(error: {})",
            literal_of(inner, &Ty::Error, items)?
        )),
        (SnapVal::Struct { fields, .. }, Ty::Result(_)) => {
            // Err is stored as the Error struct.
            literal_of(
                &SnapVal::Err(Box::new(SnapVal::Struct {
                    name: "Error".into(),
                    fields: fields.clone(),
                })),
                ty,
                items,
            )
        }
        (_, Ty::Handle(_)) => Err("task.Handle values do not persist across REPL inputs".into()),
        _ => Err(format!("cannot restore snapshot value as {ty}")),
    }
}

fn enum_literal(
    enum_name: &str,
    variant: &str,
    fields: &[(String, SnapVal)],
    items: &[Item],
) -> Result<String, String> {
    let payload = enum_payload(enum_name, variant, items);
    if payload.is_empty() {
        return Ok(variant.to_string());
    }
    let mut parts = Vec::new();
    if payload.len() == 1 && fields.len() == 1 && fields[0].0 == "payload" {
        let (pname, pty) = &payload[0];
        parts.push(format!(
            "{pname}: {}",
            literal_of(&fields[0].1, pty, items)?
        ));
    } else {
        for (pname, pty) in &payload {
            let fval = fields
                .iter()
                .find(|(n, _)| n == pname)
                .map(|(_, v)| v)
                .ok_or_else(|| format!("missing enum field `{pname}`"))?;
            parts.push(format!("{pname}: {}", literal_of(fval, pty, items)?));
        }
    }
    Ok(format!("{variant}({})", parts.join(", ")))
}

fn enum_payload(enum_name: &str, variant: &str, items: &[Item]) -> Vec<(String, Ty)> {
    for item in items {
        if let Item::Enum(e) = item {
            if e.name == enum_name {
                if let Some(v) = e.variants.iter().find(|v| v.name == variant) {
                    return v
                        .payload
                        .iter()
                        .map(|f| (f.name.clone(), resolve_named(&f.ty, items)))
                        .collect();
                }
            }
        }
    }
    Vec::new()
}

fn field_ty(struct_name: &str, field: &str, items: &[Item]) -> Ty {
    for item in items {
        if let Item::Struct(s) = item {
            if s.name == struct_name {
                if let Some(f) = s.fields.iter().find(|f| f.name == field) {
                    return resolve_named(&f.ty, items);
                }
            }
        }
    }
    match (struct_name, field) {
        ("Error", "msg" | "code") => Ty::Str,
        ("fs.Entry", "path") => Ty::Str,
        ("fs.Entry", "is_file" | "is_dir") => Ty::Bool,
        ("fs.Entry", "size") => Ty::I64,
        ("proc.Output", "stdout" | "stderr") => Ty::Str,
        ("proc.Output", "status") => Ty::I64,
        ("http.Response", "status") => Ty::I64,
        ("http.Response", "body") => Ty::Str,
        ("http.Response", "ok") => Ty::Bool,
        _ => Ty::Unknown,
    }
}

fn resolve_named(ty: &crate::ast::Type, items: &[Item]) -> Ty {
    match &ty.kind {
        crate::ast::TypeKind::List(inner) => Ty::List(Box::new(resolve_named(inner, items))),
        crate::ast::TypeKind::Map { key, value } => Ty::Map(
            Box::new(resolve_named(key, items)),
            Box::new(resolve_named(value, items)),
        ),
        crate::ast::TypeKind::Result(inner) => Ty::Result(Box::new(resolve_named(inner, items))),
        crate::ast::TypeKind::Named { name, args } => match name.as_str() {
            "i64" => Ty::I64,
            "f64" => Ty::F64,
            "bool" => Ty::Bool,
            "str" => Ty::Str,
            "void" => Ty::Void,
            "Duration" => Ty::Duration,
            "Error" => Ty::Error,
            "task.Handle" => Ty::Handle(Box::new(
                args.first()
                    .map(|a| resolve_named(a, items))
                    .unwrap_or(Ty::Unknown),
            )),
            other => {
                if items
                    .iter()
                    .any(|i| matches!(i, Item::Enum(e) if e.name == other))
                {
                    Ty::Enum(other.to_string())
                } else {
                    Ty::Struct(other.to_string())
                }
            }
        },
    }
}

fn fmt_f64(v: f64) -> String {
    let s = v.to_string();
    if s.contains('.') || s.contains('e') || s.contains('E') {
        s
    } else {
        format!("{s}.0")
    }
}

fn quote(s: &str) -> String {
    let mut out = String::from("\"");
    for c in s.chars() {
        match c {
            '\\' => out.push_str("\\\\"),
            '"' => out.push_str("\\\""),
            '\n' => out.push_str("\\n"),
            '\t' => out.push_str("\\t"),
            '\r' => out.push_str("\\r"),
            '{' => out.push_str("\\{"),
            '}' => out.push_str("\\}"),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

struct Cursor<'a> {
    bytes: &'a [u8],
    i: usize,
}

impl<'a> Cursor<'a> {
    fn take(&mut self, n: usize) -> Result<&'a [u8], String> {
        if self.i + n > self.bytes.len() {
            return Err("truncated snapshot".into());
        }
        let s = &self.bytes[self.i..self.i + n];
        self.i += n;
        Ok(s)
    }

    fn u8(&mut self) -> Result<u8, String> {
        Ok(self.take(1)?[0])
    }

    fn u32(&mut self) -> Result<u32, String> {
        let b = self.take(4)?;
        Ok(u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
    }

    fn i64(&mut self) -> Result<i64, String> {
        let b = self.take(8)?;
        Ok(i64::from_le_bytes([
            b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
        ]))
    }

    fn string(&mut self) -> Result<String, String> {
        let n = self.u32()? as usize;
        let b = self.take(n)?;
        String::from_utf8(b.to_vec()).map_err(|_| "snapshot string is not UTF-8".into())
    }

    fn val(&mut self) -> Result<SnapVal, String> {
        let tag = self.u8()?;
        Ok(match tag {
            0 => SnapVal::Void,
            1 => SnapVal::I64(self.i64()?),
            2 => {
                let bits = self.i64()? as u64;
                SnapVal::F64(f64::from_bits(bits))
            }
            3 => SnapVal::Bool(self.u8()? != 0),
            4 => SnapVal::Str(self.string()?),
            5 => SnapVal::Dur(self.i64()?),
            6 => {
                let n = self.u32()? as usize;
                let mut items = Vec::new();
                for _ in 0..n {
                    items.push(self.val()?);
                }
                SnapVal::List(items)
            }
            7 => {
                let n = self.u32()? as usize;
                let mut entries = Vec::new();
                for _ in 0..n {
                    let is_str = self.u8()? != 0;
                    let key = if is_str {
                        SnapKey::Str(self.string()?)
                    } else {
                        SnapKey::I64(self.i64()?)
                    };
                    entries.push((key, self.val()?));
                }
                SnapVal::Map(entries)
            }
            8 => {
                let name = self.string()?;
                let n = self.u32()? as usize;
                let mut fields = Vec::new();
                for _ in 0..n {
                    fields.push((self.string()?, self.val()?));
                }
                SnapVal::Struct { name, fields }
            }
            9 => {
                let name = self.string()?;
                let n = self.u32()? as usize;
                let mut fields = Vec::new();
                for _ in 0..n {
                    fields.push((self.string()?, self.val()?));
                }
                SnapVal::Enum { name, fields }
            }
            10 => SnapVal::Ok(Box::new(self.val()?)),
            11 => {
                let name = self.string()?;
                let n = self.u32()? as usize;
                let mut fields = Vec::new();
                for _ in 0..n {
                    fields.push((self.string()?, self.val()?));
                }
                SnapVal::Err(Box::new(SnapVal::Struct { name, fields }))
            }
            12 => SnapVal::Void,
            _ => SnapVal::Other,
        })
    }
}
