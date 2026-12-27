#ifndef RODEO_SESSION_TEST_INPUT_H
#define RODEO_SESSION_TEST_INPUT_H

#include "session.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT(s) ((RdcText){s, sizeof(s) - 1})

static void same(RdcText t, const char *s) {
    assert(t.len == strlen(s) && !memcmp(t.data, s, t.len));
}

/* Own the parser and semantic type storage as a unit. */
typedef struct {
    RdcLexed lex;
    RdcParsedProgram program;
    RdcParsedBlock block;
    RdcTy types[4];
    char bytes[];
} Owner;

static size_t live;

static void release(void *p) {
    Owner *o = p;
    rdc_program_free(&o->program);
    rdc_block_free(&o->block);
    rdc_lex_free(&o->lex);
    free(o);
    assert(live);
    --live;
}

static RdcSessionInput parse_bytes(const char *s, size_t len) {
    Owner *o = calloc(1, sizeof *o + len);
    assert(o);
    ++live;
    memcpy(o->bytes, s, len);
    RdcSessionInput in = {.source = {o->bytes, len}, .owner = o, .release = release};
    RdcLexed *lex = &o->lex;
    assert(rdc_lex(o->bytes, len, lex) == RDC_LEX_OK && !lex->error_count);
    const RdcToken *first = lex->tokens;
    while (first->kind == RDC_NEWLINE) ++first;
    if (first->kind == RDC_FN || first->kind == RDC_STRUCT || first->kind == RDC_ENUM) {
        assert(rdc_parse_program(lex, &o->program) == RDC_PARSE_OK);
        assert(!o->program.errors && o->program.items);
        in.item = o->program.items;
    } else {
        /* Test adapter for the existing block entry point. Bracket tokens
         * preserve every original source offset, line and column. */
        size_t n = lex->token_count;
        RdcToken *t = calloc(n + 2, sizeof *t);
        assert(t);
        t[0].kind = RDC_LBRACE;
        memcpy(t + 1, lex->tokens, n * sizeof *t);
        t[n + 1] = t[n];
        t[n].kind = RDC_RBRACE;
        free(lex->tokens);
        lex->tokens = t;
        lex->token_count += 2;
        assert(rdc_parse_block(lex, &o->block) == RDC_PARSE_OK);
        assert(!o->block.errors && o->block.root);
        in.stmt = o->block.root->statements;
    }
    return in;
}

static RdcSessionInput parse(const char *s) {
    return parse_bytes(s, strlen(s));
}

static RdcSessionInput integer(const char *source) {
    RdcSessionInput in = parse(source);
    Owner *o = in.owner;
    o->types[0].kind = RDC_TY_I64;
    in.ty = o->types;
    in.placeholder = TEXT("0");
    return in;
}

static void commit(RdcSession *s, RdcSessionInput in) {
    assert(rdc_session_commit(s, &in) == RDC_SESSION_OK);
    assert(!in.owner && !in.release && !in.item && !in.stmt && !in.source.data);
}

#endif
