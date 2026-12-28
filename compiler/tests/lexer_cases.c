/* Shared by the native suite and c_lexer.rs. Run in an empty temporary
 * directory. Keep binary inputs out of argv and shell variables. */
#include <stdio.h>
#include <stdlib.h>

static FILE *create(const char *name) {
    FILE *file = fopen(name, "wbx");
    if (!file) {
        perror(name);
        exit(1);
    }
    return file;
}

static void finish(FILE *file) {
    if (ferror(file) || fclose(file)) exit(1);
}

static void fixture(const char *name, const char *data, size_t len) {
    FILE *file = create(name);
    if (fwrite(data, 1, len, file) != len) exit(1);
    finish(file);
}

/* sizeof preserves embedded NULs. */
#define CASE(name, text) fixture(name, text, sizeof(text) - 1)

int main(void) {
    CASE("00.ok", "");
    CASE("01.ok", "let var fn struct enum match for in where if else while break continue return true false");
    CASE("02.ok", "let2 extern _ _9 falsey A0  // λ\r\n\t\r // EOF");
    CASE("03.ok", "( ) { } [ ] , : . .. -> ? ! + - * / % = == != < <= > >= && ||\n");
    CASE("04.error", "0 0001 1..2 1. 1.foo 0.125 1.2e3 1.2.3 2msX 2mX 2s0 2h_ 1ms 1h 2m 3s");
    CASE("05.error", "9223372036854775807 9223372036854775808 9223372036854775808ms");
    CASE("06.error", "9223372036854775s 9223372036854776s 153722867280912m 153722867280913m");
    CASE("07.error", "2562047788015h 2562047788016h -1 9007199254740993.0");
    CASE("08.ok", "\"\" \"🐎\\n\\t\\r\\\\\\\"\\{\\}\" \"{x.contains(\"a\")}\" \"{{}}\"");
    CASE("09.error", "\0 & | ; @\n\"a\0b\\q\\🐎\" \"unterminated\nlet\n\"ends\\");
    CASE("10.error", "\"escape\\\nnewline\" \"missing {brace\"");
    CASE("11.error", "// invalid UTF-8 \xed\xa0\x80");

    FILE *long_number = create("12.error");
    for (int i = 0; i < 4096; ++i) fputc('9', long_number);
    fputs(" 0.", long_number);
    for (int i = 0; i < 500; ++i) fputc('0', long_number);
    fputc('1', long_number);
    finish(long_number);

    FILE *mixed = create("13.error");
    const char *next[] = {"=", ".", "m", "/", "\n", "🐎"};
    for (int c = 0; c < 128; ++c) {
        for (size_t i = 0; i < sizeof next / sizeof *next; ++i) {
            fputc(c, mixed);
            fputs(next[i], mixed);
            fputc('\n', mixed);
        }
    }
    finish(mixed);
    return 0;
}
