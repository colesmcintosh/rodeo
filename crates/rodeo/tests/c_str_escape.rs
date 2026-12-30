use std::fs;
use std::process::Command;

fn rodeo() -> Command {
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
}

#[test]
fn ride_preserves_escaped_string_bytes() {
    let dir = std::env::temp_dir().join("rodeo-c-str-escape");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join("escape.rodeo");
    // Raw NUL, DEL, trigraphs, quotes, UTF-8, and a hex digit after a high byte.
    let src = concat!(
        "fn main() -> void {\n",
        "    print(\"??/n\")\n",
        "    print(\"??=\")\n",
        "    print(\"a??(b\")\n",
        "    print(\"quote:\\\" slash:\\\\\")\n",
        "    print(\"\u{e9}\u{1f40e}1\")\n",
        "    print(\"nul:\0b\")\n",
        "    print(str(\"nul:\0b\".len()))\n",
        "    print(\"del:\u{7f}a\")\n",
        "}\n",
    );
    fs::write(&path, src).unwrap();
    let output = rodeo().arg("ride").arg(&path).output().unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(
        output.stdout,
        b"??/n\n??=\na??(b\nquote:\" slash:\\\n\xc3\xa9\xf0\x9f\x90\x8e1\nnul:\x00b\n6\ndel:\x7fa\n"
    );
}
