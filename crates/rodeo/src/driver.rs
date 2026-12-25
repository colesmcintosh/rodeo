use crate::check::compile_check;
use crate::codegen::emit_c;
use crate::diag::{render_human, Diagnostic};
use std::collections::hash_map::DefaultHasher;
use std::fs;
use std::hash::{Hash, Hasher};
use std::path::{Path, PathBuf};
use std::process::Command;

pub struct CompileOk {
    pub binary: PathBuf,
}

pub fn compile_file(path: &Path, out: Option<&Path>) -> Result<CompileOk, Vec<Diagnostic>> {
    let source = read_source(path)?;
    compile_source(path, &source, out)
}

pub fn compile_source(
    path: &Path,
    source: &str,
    out: Option<&Path>,
) -> Result<CompileOk, Vec<Diagnostic>> {
    let file = path.display().to_string();
    let (diagnostics, program) = compile_check(&file, source);
    if !diagnostics.is_empty() {
        return Err(diagnostics);
    }
    let c_src = emit_c(&program);
    let cache = cache_dir();
    fs::create_dir_all(&cache).ok();
    let hash = hash_source(source);
    let work = cache.join(&hash);
    fs::create_dir_all(&work).map_err(|err| io_diag(path, err))?;
    let c_path = work.join("out.c");
    let rt_c = work.join("rodeo_rt.c");
    let rt_h = work.join("rodeo_rt.h");
    fs::write(&c_path, c_src).map_err(|err| io_diag(path, err))?;
    fs::write(&rt_c, include_str!("../runtime/rodeo_rt.c")).map_err(|err| io_diag(path, err))?;
    fs::write(&rt_h, include_str!("../runtime/rodeo_rt.h")).map_err(|err| io_diag(path, err))?;
    let binary = out
        .map(Path::to_path_buf)
        .unwrap_or_else(|| work.join("a.out"));
    if binary.exists() && out.is_none() {
        return Ok(CompileOk { binary });
    }
    let cc = std::env::var("CC").unwrap_or_else(|_| "cc".into());
    let status = Command::new(&cc)
        .args([
            "-O2",
            "-std=c11",
            "-o",
            binary.to_str().unwrap_or("a.out"),
            c_path.to_str().unwrap(),
            rt_c.to_str().unwrap(),
            "-I",
            work.to_str().unwrap(),
            "-pthread",
        ])
        .status()
        .map_err(|err| {
            vec![crate::diag::Diagnostic::error(
                "E0401",
                file.clone(),
                crate::span::Span::dummy(),
                format!("failed to invoke C compiler `{cc}`: {err}"),
                "install clang or gcc and ensure `cc` is on PATH",
            )]
        })?;
    if !status.success() {
        return Err(vec![crate::diag::Diagnostic::error(
            "E0402",
            file,
            crate::span::Span::dummy(),
            "C compiler failed",
            "re-run with the generated C if you are debugging the compiler",
        )]);
    }
    Ok(CompileOk { binary })
}

pub fn run_binary(binary: &Path, args: &[String]) -> i32 {
    match Command::new(binary).args(args).status() {
        Ok(status) => {
            if let Some(code) = status.code() {
                return code;
            }
            #[cfg(unix)]
            {
                use std::os::unix::process::ExitStatusExt;
                if let Some(sig) = status.signal() {
                    if sig == 11 {
                        eprintln!("error: stack overflow (recursion too deep)");
                    } else {
                        eprintln!("error: runtime crash (signal {sig})");
                    }
                    eprintln!("fix: check indexes, recursion depth, and division");
                    return 1;
                }
            }
            1
        }
        Err(_) => 1,
    }
}

pub fn read_source(path: &Path) -> Result<String, Vec<Diagnostic>> {
    let bytes = fs::read(path).map_err(|err| {
        vec![crate::diag::Diagnostic::error(
            "E0400",
            path.display().to_string(),
            crate::span::Span::dummy(),
            format!("cannot read `{}`: {err}", path.display()),
            "pass a readable .rodeo file",
        )]
    })?;
    String::from_utf8(bytes).map_err(|_| {
        vec![crate::diag::Diagnostic::error(
            "E0403",
            path.display().to_string(),
            crate::span::Span::dummy(),
            format!("`{}` is not valid UTF-8", path.display()),
            "save the file as UTF-8",
        )]
    })
}

pub fn print_diags(file: &str, diags: &[Diagnostic], json: bool) {
    if json {
        print!("{}", crate::diag::render_json(file, diags));
    } else {
        eprint!("{}", render_human(diags));
    }
}

fn cache_dir() -> PathBuf {
    if let Ok(dir) = std::env::var("RODEO_CACHE") {
        return PathBuf::from(dir);
    }
    std::env::temp_dir().join("rodeo-cache")
}

fn hash_source(source: &str) -> String {
    let mut hasher = DefaultHasher::new();
    source.hash(&mut hasher);
    env!("CARGO_PKG_VERSION").hash(&mut hasher);
    include_str!("../runtime/rodeo_rt.c").hash(&mut hasher);
    include_str!("../runtime/rodeo_rt.h").hash(&mut hasher);
    format!("{:x}", hasher.finish())
}

fn io_diag(path: &Path, err: std::io::Error) -> Vec<Diagnostic> {
    vec![crate::diag::Diagnostic::error(
        "E0400",
        path.display().to_string(),
        crate::span::Span::dummy(),
        format!("{err}"),
        "check filesystem permissions",
    )]
}
