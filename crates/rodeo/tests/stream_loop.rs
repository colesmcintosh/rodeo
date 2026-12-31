use std::fs;
use std::process::Command;

fn ride(name: &str, src: &str) -> std::process::Output {
    let dir = std::env::temp_dir().join("rodeo-stream-loop");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap()
}

fn stdout_ok(output: &std::process::Output) -> String {
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    String::from_utf8_lossy(&output.stdout).into_owned()
}

fn generated_c(name: &str, src: &str) -> String {
    let (diagnostics, program) = rodeo::check::compile_check(name, src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    rodeo::codegen::emit_c(&program)
}

#[test]
fn streamed_one_byte_splits_scan_with_memchr() {
    let generated = generated_c(
        "stream-memchr.rodeo",
        r#"
fn main() -> !void {
    let body: str = "alpha beta\ngamma"
    for line: str in body.lines() {
        for word: str in line.split(" ") where word != "" {
            print(word)
        }
    }
}
"#,
    );
    assert!(
        generated.contains("memchr("),
        "one-byte streamed splits should scan with memchr:\n{generated}"
    );
    assert_eq!(
        stdout_ok(&ride(
            "stream-memchr.rodeo",
            r#"
fn main() -> !void {
    let body: str = "alpha beta\ngamma"
    for line: str in body.lines() {
        for word: str in line.split(" ") where word != "" {
            print(word)
        }
    }
}
"#
        )),
        "alpha\nbeta\ngamma\n"
    );
}

#[test]
fn streamed_nonempty_filter_skips_empty_parts_by_length() {
    let src = format!(
        r#"
fn show(label: str, text: str, sep: str) -> void {{
    print(label)
    for part: str in text.split(sep) where part != "" {{
        print("[{{part}}]")
    }}
}}
fn main() -> !void {{
    show("empty-text", "", " ")
    show("empty-sep", "ab", "")
    show("only-seps", "   ", " ")
    show("spaces", "  a  b  ", " ")
    show("newlines", "keep\n\nlast\n", "\n")
    show("utf8", "café  日本語 ", " ")
    show("nbsp", "a{nbsp}b  c", " ")
    for part: str in "x,,y".split(",") where (part) != ("") {{
        print("group[{{part}}]")
    }}
}}
"#,
        nbsp = '\u{a0}'
    );
    let generated = generated_c("stream-skip-empty.rodeo", &src);
    assert!(
        generated.contains("memchr("),
        "one-byte nonempty splits should still scan with memchr:\n{generated}"
    );
    assert!(
        !generated.contains("rd_ne("),
        "where x != \"\" should not box and call rd_ne on every token:\n{generated}"
    );
    assert!(
        generated.contains(" - ") && generated.contains(" == 0") && generated.contains("continue;"),
        "empty split parts should be skipped by comparing part length:\n{generated}"
    );
    let other = generated_c(
        "stream-skip-other.rodeo",
        r#"
fn main() -> !void {
    for word: str in "keep drop keep".split(" ") where word != "drop" {
        print(word)
    }
}
"#,
    );
    assert!(
        other.contains("rd_ne("),
        "where x != \"drop\" must keep rd_ne:\n{other}"
    );
    assert_eq!(
        stdout_ok(&ride("stream-skip-empty.rodeo", &src)),
        "empty-text\nempty-sep\n[ab]\nonly-seps\nspaces\n[a]\n[b]\nnewlines\n[keep]\n[last]\nutf8\n[café]\n[日本語]\nnbsp\n[a\u{a0}b]\n[c]\ngroup[x]\ngroup[y]\n"
    );
}

#[test]
fn streamed_lines_nonempty_filter_matches_list_on_crlf() {
    let src = r#"
fn show(tag: str, text: str) -> void {
    print(tag)
    for line: str in text.lines() where line != "" {
        print("stream[{line}]")
    }
    for line: str in text.lines() {
        if line != "" {
            print("body[{line}]")
        }
    }
    let rows: [str] = text.lines()
    print(str(rows.len()))
    for line: str in rows where line != "" {
        print("list[{line}]")
    }
    for line: str in text.lines() where line.len() != 0 {
        print("lenf[{line}]")
    }
}
fn main() -> !void {
    show("crlf", "a\r\n\r\nb\r\n")
    show("crlf-no-final", "a\r\n\r\nb")
    show("only-crlf", "\r\n")
    show("bare-cr", "\r")
    show("empty", "")
    show("lf-blank", "a\n\nb\n")
    show("final-cr", "a\r")
}
"#;
    let generated = generated_c("stream-lines-crlf.rodeo", src);
    assert!(
        generated.contains("memchr("),
        "streamed lines should still scan with memchr:\n{generated}"
    );
    assert!(
        generated.contains("rd_ne("),
        "where line != \"\" on lines() must keep rd_ne; lines can leave a lone CR after CRLF:\n{generated}"
    );
    assert!(
        !generated.contains(" == 0) {"),
        "lines() nonempty filter should not skip by scanned part length:\n{generated}"
    );
    let out = stdout_ok(&ride("stream-lines-crlf.rodeo", src));
    let expected = concat!(
        "crlf\n",
        "stream[a\r]\nstream[\r]\nstream[b\r]\n",
        "body[a\r]\nbody[\r]\nbody[b\r]\n",
        "3\n",
        "list[a\r]\nlist[\r]\nlist[b\r]\n",
        "lenf[a\r]\nlenf[\r]\nlenf[b\r]\n",
        "crlf-no-final\n",
        "stream[a\r]\nstream[\r]\nstream[b]\n",
        "body[a\r]\nbody[\r]\nbody[b]\n",
        "3\n",
        "list[a\r]\nlist[\r]\nlist[b]\n",
        "lenf[a\r]\nlenf[\r]\nlenf[b]\n",
        "only-crlf\n",
        "stream[\r]\n",
        "body[\r]\n",
        "1\n",
        "list[\r]\n",
        "lenf[\r]\n",
        "bare-cr\n",
        "stream[\r]\n",
        "body[\r]\n",
        "1\n",
        "list[\r]\n",
        "lenf[\r]\n",
        "empty\n",
        "0\n",
        "lf-blank\n",
        "stream[a]\nstream[b]\n",
        "body[a]\nbody[b]\n",
        "3\n",
        "list[a]\nlist[b]\n",
        "lenf[a]\nlenf[b]\n",
        "final-cr\n",
        "stream[a\r]\n",
        "body[a\r]\n",
        "1\n",
        "list[a\r]\n",
        "lenf[a\r]\n",
    );
    assert_eq!(out, expected);
}

#[test]
fn streamed_splits_keep_empty_multibyte_and_runtime_separators() {
    let output = ride(
        "stream-split-edges.rodeo",
        r#"
fn show(label: str, text: str, sep: str) -> void {
    print(label)
    for part: str in text.split(sep) {
        print("[{part}]")
    }
}
fn main() -> !void {
    show("empty-sep", "ab", "")
    show("empty-text", "", ",")
    show("edges", ",a,,b,", ",")
    show("multi", "a<>b<><>c<>", "<>")
    show("overlap", "aaaa", "aa")
    show("runtime-one", "x y", " ")
    let body: str = "keep\n\nlast\n"
    for line: str in body.lines() {
        print("line[{line}]")
    }
}
"#,
    );
    assert_eq!(
        stdout_ok(&output),
        "empty-sep\n[ab]\nempty-text\n[]\nedges\n[]\n[a]\n[]\n[b]\n[]\nmulti\n[a]\n[b]\n[]\n[c]\n[]\noverlap\n[]\n[]\n[]\nruntime-one\n[x]\n[y]\nline[keep]\nline[]\nline[last]\n"
    );
}

#[test]
fn streamed_word_frequency_counts_match_manual_totals() {
    let output = ride(
        "stream-wordfreq.rodeo",
        r#"
fn main() -> !void {
    let body: str = "red blue red\nblue red green\n"
    let counts: {str: i64} = {}
    for line: str in body.lines() {
        for word: str in line.split(" ") where word != "" {
            counts.set(word, counts.get_or(word, 0) + 1)
        }
    }
    print("{counts["red"]} {counts["blue"]} {counts["green"]} {counts.len()}")
}
"#,
    );
    assert_eq!(stdout_ok(&output), "3 2 1 3\n");
}

#[test]
fn continue_skips_lines_from_lines() {
    let output = ride(
        "lines_continue.rodeo",
        r#"
fn main() -> !void {
    let body: str = "skip\nkeep\nskip\nkeep2\n"
    for line: str in body.lines() {
        if line == "skip" {
            continue
        }
        print(line)
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "keep\nkeep2\n");
}

#[test]
fn continue_skips_empty_split_parts_without_hanging() {
    let output = ride(
        "split_continue.rodeo",
        r#"
fn main() -> !void {
    let line: str = "a,,b,"
    for part: str in line.split(",") {
        if part == "" {
            continue
        }
        print(part)
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "a\nb\n");
}

#[test]
fn continue_in_nested_stream_loops_advances_the_inner_loop() {
    let output = ride(
        "nested_continue.rodeo",
        r#"
fn main() -> !void {
    let body: str = "a,skip,b\nskip,c\n"
    for line: str in body.lines() {
        if line.starts_with("skip") {
            continue
        }
        for part: str in line.split(",") {
            if part == "skip" {
                continue
            }
            print(part)
        }
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "a\nb\n");
}

#[test]
fn break_still_leaves_a_lines_loop() {
    let output = ride(
        "lines_break.rodeo",
        r#"
fn main() -> !void {
    let body: str = "a\nb\nc\n"
    for line: str in body.lines() {
        if line == "b" {
            break
        }
        print(line)
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "a\n");
}

#[test]
fn continue_still_works_in_list_range_and_while_loops() {
    let output = ride(
        "plain_continue.rodeo",
        r#"
fn main() -> !void {
    let xs: [str] = ["a", "skip", "b"]
    for x: str in xs {
        if x == "skip" {
            continue
        }
        print(x)
    }
    for i: i64 in 0..4 {
        if i == 1 {
            continue
        }
        print(str(i))
    }
    var n: i64 = 0
    while n < 4 {
        n = n + 1
        if n == 2 {
            continue
        }
        print("w{n}")
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "a\nb\n0\n2\n3\nw1\nw3\nw4\n");
}

#[test]
fn stream_views_initialize_capacity_and_do_not_mutate_input() {
    let src = r#"
fn main() -> !void {
    let text: str = "a,b\nc,d\n"
    for line: str in text.lines() {
        for part: str in line.split(",") {
            var extended: str = part
            extended = extended + "!"
            print(extended)
            print(part)
        }
    }
    print(text)
}
"#;
    let (diagnostics, program) = rodeo::check::compile_check("stream-view.rodeo", src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let generated = rodeo::codegen::emit_c(&program);
    // Both streamed line and split-part values are borrowed string views.
    assert_eq!(
        generated.matches(".as.s.cap = 0;").count(),
        2,
        "{generated}"
    );
    let output = ride("stream-view.rodeo", src);
    assert_eq!(
        stdout_ok(&output),
        "a!\na\nb!\nb\nc!\nc\nd!\nd\na,b\nc,d\n\n"
    );
}

#[test]
fn generated_static_literals_are_immutable_and_usable_in_c_calls() {
    let src = r#"
fn main() -> !void {
    var a: str = "abc"
    var b: str = "abc"
    a = a + "!"
    b = b + "?"
    print(a)
    print(b)
    print("abc")
    print("hi {a} bye")
    for part: str in "x,,y".split(",") {
        print("[{part}]")
    }
    let out: proc.Output = proc.run(["/bin/echo", "literal"])?
    print(out.stdout.trim())
}
"#;
    let (diagnostics, program) = rodeo::check::compile_check("static-literal.rodeo", src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let generated = rodeo::codegen::emit_c(&program);
    assert!(
        generated.contains("rd_str_static(\"abc\", 3)"),
        "{generated}"
    );
    assert!(!generated.contains("rd_str_lit(\"abc\", 3)"), "{generated}");
    let output = ride("static-literal.rodeo", src);
    assert_eq!(
        stdout_ok(&output),
        "abc!\nabc?\nabc\nhi abc! bye\n[x]\n[]\n[y]\nliteral\n"
    );
}

#[test]
fn indexed_splits_use_local_storage_and_preserve_string_views() {
    let src = r#"
fn field(text: str, sep: str, index: i64) -> str {
    let parts: [str] = text.split(sep)
    return parts[index]
}
fn main() -> !void {
    let saved: [str] = []
    for line: str in "a,b\nc,d\n".lines() {
        let fields: [str] = line.split(",")
        saved.push(fields[1])
        var extended: str = fields[0]
        extended = extended + "!"
        print(extended)
        print(fields[0])
    }
    print(saved.join("|"))
    print(field("abc", "", 0))
    print(field("", ",", 0))
    print(field("aaa", "aa", 1))
    print(field("::left::::", "::", 0))
    print(field("::left::::", "::", 2))
    print(field("::left::::", "::", 3))
    print(field("a→café→b", "→", 1))
    print(field("a,b,c,d,e,f,g,h,i,", ",", 8))
    print(field("a,b,c,d,e,f,g,h,i,", ",", 9))
}
"#;
    let (diagnostics, program) = rodeo::check::compile_check("indexed.rodeo", src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let generated = rodeo::codegen::emit_c(&program);
    assert_eq!(
        generated.matches("rd_str_split_local(").count(),
        2,
        "{generated}"
    );
    assert_eq!(
        stdout_ok(&ride("indexed.rodeo", src)),
        "a!\na\nc!\nc\nb|d\nabc\n\na\n\n\n\ncafé\ni\n\n"
    );
}

#[test]
fn indexed_splits_keep_bounds_checks_at_the_read() {
    for index in [-1, 2] {
        let src = format!(
            r#"
fn main() -> !void {{
    let parts: [str] = "a,".split(",")
    print(parts[0])
    print(parts[{index}])
}}
"#
        );
        let output = ride("split_bounds.rodeo", &src);
        assert!(!output.status.success());
        assert_eq!(output.stdout, b"a\n");
        assert!(String::from_utf8_lossy(&output.stderr).contains("list index out of bounds"));
    }
}

#[test]
fn escaping_and_mutated_splits_keep_arena_storage() {
    let src = r#"
fn get_parts(text: str) -> [str] {
    let parts: [str] = text.split(",")
    print(parts[0])
    return parts
}
fn extend(items: [str]) -> str {
    items.push("added")
    return items[1]
}
fn main() -> !void {
    let saved: [[str]] = []
    for line: str in "a,b\nc,d\n".lines() {
        saved.push(get_parts(line))
    }
    print(saved[0][1])
    let alias_source: [str] = "x,y".split(",")
    let alias: [str] = alias_source
    alias.push("z")
    print(alias_source[2])
    let mutable: [str] = "first".split(",")
    mutable.push("second")
    print(mutable[1])
    let hidden: [str] = "item".split(",")
    print("{extend(hidden)}")
    print(hidden[1])
}
"#;
    let (diagnostics, program) = rodeo::check::compile_check("escaping.rodeo", src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let generated = rodeo::codegen::emit_c(&program);
    assert_eq!(generated.matches("rd_str_split(").count(), 4, "{generated}");
    assert_eq!(
        stdout_ok(&ride("escaping.rodeo", src)),
        "a\nc\nb\nz\nsecond\nadded\nadded\n"
    );
}

#[test]
fn indexed_writes_do_not_qualify_for_local_split_storage() {
    let src = r#"
fn main() -> !void {
    let fields: [str] = "x,y".split(",")
    fields[0] = "changed"
    print(fields[0])
}
"#;
    let (diagnostics, program) = rodeo::check::compile_check("split-write.rodeo", src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let generated = rodeo::codegen::emit_c(&program);
    assert!(generated.contains("rd_str_split("), "{generated}");
    assert_eq!(stdout_ok(&ride("split-write.rodeo", src)), "changed\n");
}

#[test]
fn indexed_writes_update_shared_list_storage() {
    let src = r#"
fn main() -> !void {
    let words: [str] = "abc:def".split(":")
    let alias: [str] = words
    alias[0] = "hello"
    print(words.join(":"))
    let numbers: [i64] = [1, 2]
    numbers[1] = numbers[0] + 41
    print(str(numbers[1]))
    let flags: [bool] = [false]
    flags[0] = true
    print(str(flags.get(0)?))
}
"#;
    assert_eq!(
        stdout_ok(&ride("list-write.rodeo", src)),
        "hello:def\n42\ntrue\n"
    );
}

#[test]
fn indexed_writes_check_list_bounds() {
    for index in [-1, 2] {
        let src = format!(
            r#"
fn main() -> !void {{
    let items: [i64] = [1, 2]
    items[{index}] = 3
}}
"#
        );
        let output = ride("list-write-bounds.rodeo", &src);
        assert_eq!(output.status.code(), Some(1));
        assert!(String::from_utf8_lossy(&output.stderr).contains("list index out of bounds"));
    }
}
