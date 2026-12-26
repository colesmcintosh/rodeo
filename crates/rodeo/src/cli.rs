//! Command-line interface for the Rodeo toolchain.
//!
//! Personality lives in the command names (`ride`, `brand`, `wrangle`, `rope`,
//! `corral`, `saddle`). Each command also answers to a plain alias (`run`, `build`,
//! `fmt`, `check`, `pkg`, `repl`).

use std::env;
use std::ffi::OsString;
use std::io::{self, Write};
use std::process::ExitCode;

/// Crate version printed by `rodeo version`.
pub const VERSION: &str = env!("CARGO_PKG_VERSION");

/// Parsed invocation of the `rodeo` binary.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Invocation {
    pub command: Command,
    pub args: Vec<String>,
}

/// Toolchain commands. Themed names and plain aliases map to the same variant.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Command {
    Ride,
    Brand,
    Wrangle,
    Rope,
    Corral,
    Saddle,
    Help,
    Version,
}

impl Command {
    pub fn themed_name(self) -> &'static str {
        match self {
            Command::Ride => "ride",
            Command::Brand => "brand",
            Command::Wrangle => "wrangle",
            Command::Rope => "rope",
            Command::Corral => "corral",
            Command::Saddle => "saddle",
            Command::Help => "help",
            Command::Version => "version",
        }
    }

    pub fn alias(self) -> Option<&'static str> {
        match self {
            Command::Ride => Some("run"),
            Command::Brand => Some("build"),
            Command::Wrangle => Some("fmt"),
            Command::Rope => Some("check"),
            Command::Corral => Some("pkg"),
            Command::Saddle => Some("repl"),
            Command::Help | Command::Version => None,
        }
    }

    pub fn summary(self) -> &'static str {
        match self {
            Command::Ride => "compile and run a .rodeo file",
            Command::Brand => "compile a .rodeo file to a native binary",
            Command::Wrangle => "format a .rodeo file",
            Command::Rope => "type-check a .rodeo file",
            Command::Corral => "package manager (stub in v0)",
            Command::Saddle => "start an interactive session",
            Command::Help => "show this help",
            Command::Version => "print the compiler version",
        }
    }
}

/// Map a command token to a [`Command`]. Unknown names return `None`.
pub fn parse_command(name: &str) -> Option<Command> {
    match name {
        "ride" | "run" => Some(Command::Ride),
        "brand" | "build" => Some(Command::Brand),
        "wrangle" | "fmt" => Some(Command::Wrangle),
        "rope" | "check" => Some(Command::Rope),
        "corral" | "pkg" => Some(Command::Corral),
        "saddle" | "repl" => Some(Command::Saddle),
        "help" | "-h" | "--help" => Some(Command::Help),
        "version" | "-V" | "--version" => Some(Command::Version),
        _ => None,
    }
}

/// Parse argv (without the program name) into an [`Invocation`].
pub fn parse_args<I, S>(args: I) -> Result<Invocation, String>
where
    I: IntoIterator<Item = S>,
    S: Into<String>,
{
    let mut iter = args.into_iter().map(Into::into);
    let Some(first) = iter.next() else {
        return Ok(Invocation {
            command: Command::Help,
            args: Vec::new(),
        });
    };

    let Some(command) = parse_command(&first) else {
        return Err(format!(
            "unknown command `{first}`\nfix: run `rodeo help` and use ride, brand, wrangle, rope, saddle, or corral (or the aliases run, build, fmt, check, repl, pkg)"
        ));
    };

    Ok(Invocation {
        command,
        args: iter.collect(),
    })
}

pub fn help_text() -> String {
    let mut out = String::new();
    out.push_str("Rodeo ");
    out.push_str(VERSION);
    out.push_str(" — a natively compiled language for AI agents\n\n");
    out.push_str("Usage:\n  rodeo <command> [args]\n\n");
    out.push_str("Commands:\n");
    for command in [
        Command::Ride,
        Command::Brand,
        Command::Wrangle,
        Command::Rope,
        Command::Corral,
        Command::Saddle,
        Command::Help,
        Command::Version,
    ] {
        let names = match command.alias() {
            Some(alias) => format!("{}, {}", command.themed_name(), alias),
            None => command.themed_name().to_string(),
        };
        out.push_str(&format!("  {names:<16} {}\n", command.summary()));
    }
    out.push_str("\nExamples:\n");
    out.push_str("  rodeo ride script.rodeo\n");
    out.push_str("  rodeo rope --json script.rodeo\n");
    out.push_str("  rodeo brand script.rodeo -o script\n");
    out
}

/// Run the CLI with the given argv (including the program name).
pub fn run<I>(argv: I) -> ExitCode
where
    I: IntoIterator<Item = OsString>,
{
    let mut argv = argv.into_iter();
    let _program = argv.next();
    let args: Vec<String> = argv.map(|s| s.to_string_lossy().into_owned()).collect();

    match parse_args(args) {
        Ok(invocation) => dispatch(invocation),
        Err(message) => {
            let _ = writeln!(io::stderr(), "error: {message}");
            ExitCode::from(2)
        }
    }
}

fn dispatch(invocation: Invocation) -> ExitCode {
    match invocation.command {
        Command::Help => {
            print!("{}", help_text());
            ExitCode::SUCCESS
        }
        Command::Version => {
            println!("rodeo {VERSION}");
            ExitCode::SUCCESS
        }
        Command::Corral => cmd_corral(&invocation.args),
        Command::Ride => cmd_ride(&invocation.args),
        Command::Brand => cmd_brand(&invocation.args),
        Command::Wrangle => cmd_wrangle(&invocation.args),
        Command::Rope => cmd_rope(&invocation.args),
        Command::Saddle => cmd_saddle(&invocation.args),
    }
}

fn cmd_saddle(args: &[String]) -> ExitCode {
    if args.iter().any(|a| a == "-h" || a == "--help") {
        println!("rodeo saddle (repl) — start an interactive session");
        println!("usage: rodeo saddle [--json]");
        return ExitCode::SUCCESS;
    }
    if args.iter().any(|a| a == "--json") {
        return ExitCode::from(crate::repl::run_json() as u8);
    }
    ExitCode::from(crate::repl::run_stdio() as u8)
}

fn cmd_corral(args: &[String]) -> ExitCode {
    if args.iter().any(|a| a == "-h" || a == "--help") {
        println!("rodeo corral (pkg) — package manager");
        println!("v0 is a stub: Rodeo programs use the standard library and need no packages.");
        return ExitCode::SUCCESS;
    }
    println!("rodeo corral: package manager is a stub in v0");
    println!("fix: Rodeo v0 programs use the built-in standard library; no packages are required");
    ExitCode::SUCCESS
}

fn cmd_ride(args: &[String]) -> ExitCode {
    if matches!(args.first().map(String::as_str), Some("-h" | "--help")) {
        println!("rodeo ride (run) — compile and run a .rodeo file");
        println!("usage: rodeo ride file.rodeo [-- args...]");
        return ExitCode::SUCCESS;
    }
    let Some((path, rest)) = split_file_args(args) else {
        let _ = writeln!(
            io::stderr(),
            "error: `rodeo ride` needs a .rodeo file\nfix: rodeo ride script.rodeo"
        );
        return ExitCode::from(2);
    };
    match crate::driver::compile_file(std::path::Path::new(&path), None) {
        Ok(ok) => ExitCode::from(crate::driver::run_binary(&ok.binary, &rest) as u8),
        Err(diags) => {
            crate::driver::print_diags(&path, &diags, false);
            ExitCode::from(1)
        }
    }
}

fn cmd_brand(args: &[String]) -> ExitCode {
    if args.iter().any(|a| a == "-h" || a == "--help") {
        println!("rodeo brand (build) — compile a .rodeo file to a native binary");
        println!("usage: rodeo brand file.rodeo [-o path]");
        return ExitCode::SUCCESS;
    }
    let mut out: Option<String> = None;
    let mut path: Option<String> = None;
    let mut i = 0;
    while i < args.len() {
        if args[i] == "-o" {
            if i + 1 >= args.len() {
                let _ = writeln!(
                    io::stderr(),
                    "error: `-o` needs a path\nfix: rodeo brand file.rodeo -o out"
                );
                return ExitCode::from(2);
            }
            out = Some(args[i + 1].clone());
            i += 2;
            continue;
        }
        if !args[i].starts_with('-') && path.is_none() {
            path = Some(args[i].clone());
        }
        i += 1;
    }
    let Some(path) = path else {
        let _ = writeln!(
            io::stderr(),
            "error: `rodeo brand` needs a .rodeo file\nfix: rodeo brand script.rodeo -o script"
        );
        return ExitCode::from(2);
    };
    let out_path = out.unwrap_or_else(|| {
        std::path::Path::new(&path)
            .file_stem()
            .and_then(|s| s.to_str())
            .unwrap_or("a.out")
            .to_string()
    });
    match crate::driver::compile_file(
        std::path::Path::new(&path),
        Some(std::path::Path::new(&out_path)),
    ) {
        Ok(ok) => {
            println!("{}", ok.binary.display());
            ExitCode::SUCCESS
        }
        Err(diags) => {
            crate::driver::print_diags(&path, &diags, false);
            ExitCode::from(1)
        }
    }
}

fn split_file_args(args: &[String]) -> Option<(String, Vec<String>)> {
    let (path, rest) = args.split_first()?;
    if path.starts_with('-') {
        return None;
    }
    // Everything after the source file belongs to the program. Consume only
    // the optional initial separator, not literal `--` arguments after it.
    let rest = match rest.first().map(String::as_str) {
        Some("--") => &rest[1..],
        _ => rest,
    };
    Some((path.clone(), rest.to_vec()))
}

fn cmd_rope(args: &[String]) -> ExitCode {
    if args.iter().any(|a| a == "-h" || a == "--help") {
        println!("rodeo rope (check) — type-check a .rodeo file");
        println!("usage: rodeo rope [--json] file.rodeo");
        return ExitCode::SUCCESS;
    }
    let json = args.iter().any(|a| a == "--json");
    let Some(path) = args.iter().find(|a| !a.starts_with('-')) else {
        let _ = writeln!(
            io::stderr(),
            "error: `rodeo rope` needs a .rodeo file\nfix: rodeo rope script.rodeo"
        );
        return ExitCode::from(2);
    };
    let source = match crate::driver::read_source(std::path::Path::new(path)) {
        Ok(s) => s,
        Err(diags) => {
            crate::driver::print_diags(path, &diags, json);
            return ExitCode::from(1);
        }
    };
    let (diagnostics, _) = crate::check::compile_check(path, &source);
    if json {
        print!("{}", crate::diag::render_json(path, &diagnostics));
    } else if diagnostics.is_empty() {
        println!("ok");
    } else {
        eprint!("{}", crate::diag::render_human(&diagnostics));
    }
    if diagnostics.is_empty() {
        ExitCode::SUCCESS
    } else {
        ExitCode::from(1)
    }
}

fn cmd_wrangle(args: &[String]) -> ExitCode {
    if args.iter().any(|a| a == "-h" || a == "--help") {
        println!("rodeo wrangle (fmt) — format a .rodeo file");
        println!("usage: rodeo wrangle file.rodeo");
        return ExitCode::SUCCESS;
    }
    let Some(path) = args.iter().find(|a| !a.starts_with('-')) else {
        let _ = writeln!(
            io::stderr(),
            "error: `rodeo wrangle` needs a .rodeo file\nfix: rodeo wrangle script.rodeo"
        );
        return ExitCode::from(2);
    };
    let source = match std::fs::read_to_string(path) {
        Ok(s) => s,
        Err(err) => {
            let _ = writeln!(
                io::stderr(),
                "error: cannot read `{path}`: {err}\nfix: pass a readable .rodeo file"
            );
            return ExitCode::from(1);
        }
    };
    match crate::fmt::format_source(path, &source) {
        Ok(formatted) => {
            if let Err(err) = std::fs::write(path, formatted) {
                let _ = writeln!(io::stderr(), "error: cannot write `{path}`: {err}");
                return ExitCode::from(1);
            }
            ExitCode::SUCCESS
        }
        Err(diags) => {
            crate::driver::print_diags(path, &diags, false);
            ExitCode::from(1)
        }
    }
}

/// Convenience used by tests and `main`.
pub fn run_from_env() -> ExitCode {
    run(env::args_os())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn aliases_match_themed_commands() {
        assert_eq!(parse_command("ride"), Some(Command::Ride));
        assert_eq!(parse_command("run"), Some(Command::Ride));
        assert_eq!(parse_command("brand"), Some(Command::Brand));
        assert_eq!(parse_command("build"), Some(Command::Brand));
        assert_eq!(parse_command("wrangle"), Some(Command::Wrangle));
        assert_eq!(parse_command("fmt"), Some(Command::Wrangle));
        assert_eq!(parse_command("rope"), Some(Command::Rope));
        assert_eq!(parse_command("check"), Some(Command::Rope));
        assert_eq!(parse_command("corral"), Some(Command::Corral));
        assert_eq!(parse_command("pkg"), Some(Command::Corral));
        assert_eq!(parse_command("saddle"), Some(Command::Saddle));
        assert_eq!(parse_command("repl"), Some(Command::Saddle));
    }

    #[test]
    fn empty_args_show_help() {
        let invocation = parse_args(Vec::<String>::new()).unwrap();
        assert_eq!(invocation.command, Command::Help);
    }

    #[test]
    fn unknown_command_names_the_fix() {
        let err = parse_args(["gallop"]).unwrap_err();
        assert!(err.contains("unknown command `gallop`"));
        assert!(err.contains("fix:"));
        assert!(err.contains("ride"));
    }

    #[test]
    fn help_lists_every_command_and_alias() {
        let text = help_text();
        for token in [
            "ride", "run", "brand", "build", "wrangle", "fmt", "rope", "check", "corral", "pkg",
            "saddle", "repl",
        ] {
            assert!(text.contains(token), "help missing {token}");
        }
    }
}
