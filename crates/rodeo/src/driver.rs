use crate::check::compile_check;
use crate::codegen::emit_c;
use crate::diag::{render_human, Diagnostic};
use std::collections::hash_map::DefaultHasher;
use std::fs::{self, OpenOptions};
use std::hash::{Hash, Hasher};
use std::io::Write;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::atomic::{AtomicU64, Ordering};
use std::thread;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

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
    let cache = cache_dir().map_err(|err| io_diag(path, err))?;
    let hash = cache_key(source, &c_src, "");
    let work = cache.join(&hash);
    let cached = work.join("a.out");
    if out.is_none() && cached.is_file() {
        return Ok(CompileOk { binary: cached });
    }
    let binary = compile_cached(path, &file, &cache, &hash, &c_src, out)?;
    Ok(CompileOk { binary })
}

/// Compile already-checked source and generated C, including `extra` in the cache key.
pub fn compile_c(
    path: &Path,
    source: &str,
    c_src: &str,
    extra: &str,
) -> Result<CompileOk, Vec<Diagnostic>> {
    let file = path.display().to_string();
    let cache = cache_dir().map_err(|err| io_diag(path, err))?;
    let hash = cache_key(source, c_src, extra);
    let work = cache.join(&hash);
    let cached = work.join("a.out");
    if cached.is_file() {
        return Ok(CompileOk { binary: cached });
    }
    let binary = compile_cached(path, &file, &cache, &hash, c_src, None)?;
    Ok(CompileOk { binary })
}

fn compile_cached(
    path: &Path,
    file: &str,
    cache: &Path,
    hash: &str,
    c_src: &str,
    out: Option<&Path>,
) -> Result<PathBuf, Vec<Diagnostic>> {
    let work = cache.join(hash);
    let cached = work.join("a.out");
    let lock_path = cache.join(format!("{hash}.lock"));
    let _lock = CacheLock::acquire(&lock_path).map_err(|err| io_diag(path, err))?;
    if out.is_none() && cached.is_file() {
        return Ok(cached);
    }

    let tmp = cache.join(format!("{hash}.tmp.{}", unique_suffix()));
    fs::create_dir_all(&tmp).map_err(|err| io_diag(path, err))?;
    let c_path = tmp.join("out.c");
    let tmp_bin = tmp.join("a.out");
    let write_result = (|| {
        fs::write(&c_path, c_src)?;
        fs::write(
            tmp.join("rodeo_rt.h"),
            include_str!("../runtime/rodeo_rt.h"),
        )?;
        Ok::<(), std::io::Error>(())
    })();
    if let Err(err) = write_result {
        let _ = fs::remove_dir_all(&tmp);
        return Err(io_diag(path, err));
    }

    let dest = out
        .map(Path::to_path_buf)
        .unwrap_or_else(|| tmp_bin.clone());
    let cc = std::env::var("CC").unwrap_or_else(|_| "cc".into());
    let uses_http = c_src.contains("rd_http_");
    let rt_obj = ensure_runtime_object(path, file, cache, &cc, uses_http)?;
    let mut link = Command::new(&cc);
    link.args(["-O3", "-std=c11", "-o"])
        .arg(&dest)
        .arg(&c_path)
        .arg(&rt_obj)
        .arg("-I")
        .arg(&tmp)
        .arg("-pthread");
    if uses_http {
        link.arg("-lcurl");
    }
    let status = link.status().map_err(|err| {
        let _ = fs::remove_dir_all(&tmp);
        vec![crate::diag::Diagnostic::error(
            "E0401",
            file.to_string(),
            crate::span::Span::dummy(),
            format!("failed to invoke C compiler `{cc}`: {err}"),
            "install clang or gcc and ensure `cc` is on PATH",
        )]
    })?;
    if !status.success() {
        let _ = fs::remove_dir_all(&tmp);
        return Err(vec![crate::diag::Diagnostic::error(
            "E0402",
            file.to_string(),
            crate::span::Span::dummy(),
            "C compiler failed",
            if uses_http {
                "install libcurl development headers and libraries, then rebuild"
            } else {
                "read the C compiler error above and fix the generated program or toolchain"
            },
        )]);
    }

    if out.is_some() {
        let _ = fs::remove_dir_all(&tmp);
        return Ok(dest);
    }

    fs::create_dir_all(&work).map_err(|err| io_diag(path, err))?;
    match fs::rename(&tmp_bin, &cached) {
        Ok(()) => {}
        Err(_) if cached.is_file() => {}
        Err(err) => {
            let _ = fs::remove_dir_all(&tmp);
            return Err(io_diag(path, err));
        }
    }
    let _ = fs::remove_dir_all(&tmp);
    Ok(cached)
}

struct CacheLock {
    path: PathBuf,
}

impl CacheLock {
    fn acquire(path: &Path) -> std::io::Result<Self> {
        for _ in 0..1200 {
            match OpenOptions::new().write(true).create_new(true).open(path) {
                Ok(mut file) => {
                    let _ = writeln!(file, "{}", std::process::id());
                    return Ok(Self {
                        path: path.to_path_buf(),
                    });
                }
                Err(err) if err.kind() == std::io::ErrorKind::AlreadyExists => {
                    if lock_is_stale(path) {
                        let _ = fs::remove_file(path);
                    } else {
                        thread::sleep(Duration::from_millis(25));
                    }
                }
                Err(err) => return Err(err),
            }
        }
        Err(std::io::Error::new(
            std::io::ErrorKind::TimedOut,
            "timed out waiting for cache lock",
        ))
    }
}

impl Drop for CacheLock {
    fn drop(&mut self) {
        let _ = fs::remove_file(&self.path);
    }
}

fn lock_is_stale(path: &Path) -> bool {
    let Ok(meta) = fs::metadata(path) else {
        return false;
    };
    let Ok(modified) = meta.modified() else {
        return false;
    };
    modified
        .elapsed()
        .map(|age| age > Duration::from_secs(60))
        .unwrap_or(false)
}

fn unique_suffix() -> String {
    static COUNTER: AtomicU64 = AtomicU64::new(0);
    let n = COUNTER.fetch_add(1, Ordering::Relaxed);
    let nanos = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_nanos())
        .unwrap_or(0);
    format!("{}-{}-{}", std::process::id(), nanos, n)
}

pub struct RunOutput {
    pub code: i32,
    pub stdout: String,
    pub stderr: String,
}

pub fn run_binary_capture(binary: &Path, args: &[String]) -> RunOutput {
    match Command::new(binary).args(args).output() {
        Ok(output) => {
            let mut code = output.status.code().unwrap_or(1);
            let mut stderr = String::from_utf8_lossy(&output.stderr).into_owned();
            #[cfg(unix)]
            {
                use std::os::unix::process::ExitStatusExt;
                if output.status.code().is_none() {
                    if let Some(sig) = output.status.signal() {
                        if sig == 11 {
                            stderr.push_str("error: runtime crash (segmentation fault)\n");
                        } else {
                            stderr.push_str(&format!("error: runtime crash (signal {sig})\n"));
                        }
                        stderr.push_str("fix: check indexes, recursion depth, and division\n");
                        code = 1;
                    }
                }
            }
            RunOutput {
                code,
                stdout: String::from_utf8_lossy(&output.stdout).into_owned(),
                stderr,
            }
        }
        Err(err) => RunOutput {
            code: 1,
            stdout: String::new(),
            stderr: format!("error: cannot run compiled REPL binary: {err}\n"),
        },
    }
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
                        eprintln!("error: runtime crash (segmentation fault)");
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

fn libcurl_headers_available(cc: &str) -> bool {
    let probe = std::env::temp_dir().join(format!("rodeo-curl-probe-{}.c", unique_suffix()));
    if fs::write(
        &probe,
        "#include <curl/curl.h>\nint main(void){return 0;}\n",
    )
    .is_err()
    {
        return false;
    }
    let status = Command::new(cc).arg("-fsyntax-only").arg(&probe).status();
    let _ = fs::remove_file(&probe);
    matches!(status, Ok(s) if s.success())
}

fn cache_key(source: &str, c_src: &str, extra: &str) -> String {
    let mut hasher = DefaultHasher::new();
    source.hash(&mut hasher);
    // A compiler upgrade can change emitted C without changing Rodeo source
    // or the package version (particularly during development).
    c_src.hash(&mut hasher);
    extra.hash(&mut hasher);
    std::env::var("CC")
        .unwrap_or_else(|_| "cc".into())
        .hash(&mut hasher);
    env!("CARGO_PKG_VERSION").hash(&mut hasher);
    include_str!("../runtime/rodeo_rt.c").hash(&mut hasher);
    include_str!("../runtime/rodeo_rt.h").hash(&mut hasher);
    format!("{:x}", hasher.finish())
}

fn runtime_object_key(cc: &str, uses_http: bool) -> String {
    let mut hasher = DefaultHasher::new();
    include_str!("../runtime/rodeo_rt.c").hash(&mut hasher);
    include_str!("../runtime/rodeo_rt.h").hash(&mut hasher);
    cc.hash(&mut hasher);
    "-O3".hash(&mut hasher);
    "-std=c11".hash(&mut hasher);
    "-pthread".hash(&mut hasher);
    uses_http.hash(&mut hasher);
    if uses_http {
        "-DRD_WITH_CURL".hash(&mut hasher);
        "-lcurl".hash(&mut hasher);
        env!("CARGO_PKG_VERSION").hash(&mut hasher);
    }
    if let Ok(output) = Command::new(cc).arg("--version").output() {
        output.stdout.hash(&mut hasher);
        output.stderr.hash(&mut hasher);
    }
    format!("{:x}", hasher.finish())
}

fn ensure_runtime_object(
    path: &Path,
    file: &str,
    cache: &Path,
    cc: &str,
    uses_http: bool,
) -> Result<PathBuf, Vec<Diagnostic>> {
    let key = runtime_object_key(cc, uses_http);
    let dir = cache.join(format!("rt-{key}"));
    let obj = dir.join("rodeo_rt.o");
    if obj.is_file() {
        return Ok(obj);
    }
    let lock_path = cache.join(format!("rt-{key}.lock"));
    let _lock = CacheLock::acquire(&lock_path).map_err(|err| io_diag(path, err))?;
    if obj.is_file() {
        return Ok(obj);
    }
    if uses_http && !libcurl_headers_available(cc) {
        return Err(vec![crate::diag::Diagnostic::error(
            "E0404",
            file.to_string(),
            crate::span::Span::dummy(),
            "libcurl headers were not found",
            "install libcurl development files (`libcurl4-openssl-dev` on Debian/Ubuntu, or the Xcode/macOS SDK curl headers)",
        )]);
    }

    let tmp = cache.join(format!("rt-{key}.tmp.{}", unique_suffix()));
    fs::create_dir_all(&tmp).map_err(|err| io_diag(path, err))?;
    let rt_c = tmp.join("rodeo_rt.c");
    let rt_h = tmp.join("rodeo_rt.h");
    let tmp_obj = tmp.join("rodeo_rt.o");
    let write_result = (|| {
        fs::write(&rt_c, include_str!("../runtime/rodeo_rt.c"))?;
        fs::write(&rt_h, include_str!("../runtime/rodeo_rt.h"))?;
        Ok::<(), std::io::Error>(())
    })();
    if let Err(err) = write_result {
        let _ = fs::remove_dir_all(&tmp);
        return Err(io_diag(path, err));
    }

    let mut compile = Command::new(cc);
    compile
        .args(["-O3", "-std=c11", "-c"])
        .arg(&rt_c)
        .arg("-o")
        .arg(&tmp_obj)
        .arg("-I")
        .arg(&tmp)
        .arg("-pthread");
    if uses_http {
        compile.arg("-DRD_WITH_CURL");
        compile.arg(format!("-DRODEO_VERSION=\"{}\"", env!("CARGO_PKG_VERSION")));
    }
    let status = compile.status().map_err(|err| {
        let _ = fs::remove_dir_all(&tmp);
        vec![crate::diag::Diagnostic::error(
            "E0401",
            file.to_string(),
            crate::span::Span::dummy(),
            format!("failed to invoke C compiler `{cc}`: {err}"),
            "install clang or gcc and ensure `cc` is on PATH",
        )]
    })?;
    if !status.success() {
        let _ = fs::remove_dir_all(&tmp);
        return Err(vec![crate::diag::Diagnostic::error(
            "E0402",
            file.to_string(),
            crate::span::Span::dummy(),
            "C compiler failed",
            if uses_http {
                "install libcurl development headers and libraries, then rebuild"
            } else {
                "install clang or gcc and ensure `cc` is on PATH"
            },
        )]);
    }

    fs::create_dir_all(&dir).map_err(|err| io_diag(path, err))?;
    match fs::rename(&tmp_obj, &obj) {
        Ok(()) => {}
        Err(_) if obj.is_file() => {}
        Err(err) => {
            let _ = fs::remove_dir_all(&tmp);
            return Err(io_diag(path, err));
        }
    }
    let _ = fs::remove_dir_all(&tmp);
    Ok(obj)
}

fn cache_dir() -> std::io::Result<PathBuf> {
    // Explicit overrides are for controlled builds and benchmarks. The caller
    // must choose a trusted directory because cached entries are executable.
    if let Some(dir) = std::env::var_os("RODEO_CACHE") {
        let dir = PathBuf::from(dir);
        fs::create_dir_all(&dir)?;
        return Ok(dir);
    }

    let base = std::env::var_os("XDG_CACHE_HOME")
        .map(PathBuf::from)
        .filter(|p| p.is_absolute())
        .or_else(|| std::env::var_os("HOME").map(|home| PathBuf::from(home).join(".cache")))
        .filter(|p| p.is_absolute())
        .ok_or_else(|| {
            std::io::Error::new(
                std::io::ErrorKind::NotFound,
                "no user cache directory; set HOME or RODEO_CACHE to a private writable path",
            )
        })?;
    let dir = base.join("rodeo");
    let mut builder = fs::DirBuilder::new();
    builder.recursive(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::DirBuilderExt;
        builder.mode(0o700);
    }
    builder.create(&dir)?;
    let meta = fs::symlink_metadata(&dir)?;
    if !meta.is_dir() {
        return Err(std::io::Error::new(
            std::io::ErrorKind::PermissionDenied,
            "Rodeo cache must be a real directory, not a symlink",
        ));
    }
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        if meta.permissions().mode() & 0o077 != 0 {
            return Err(std::io::Error::new(
                std::io::ErrorKind::PermissionDenied,
                "Rodeo cache is not private; choose a private RODEO_CACHE directory",
            ));
        }
    }
    Ok(dir)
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

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cache_key_includes_generated_c_and_extra() {
        let original = cache_key("same source", "int main(void) {return 0;}", "");
        assert_eq!(
            original,
            cache_key("same source", "int main(void) {return 0;}", "")
        );
        assert_ne!(
            original,
            cache_key("same source", "int main(void) {return 1;}", "")
        );
        assert_ne!(
            original,
            cache_key("same source", "int main(void) {return 0;}", "snapshot")
        );
    }
}
