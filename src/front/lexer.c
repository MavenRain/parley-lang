#include <string.h>

#include "front/lexer.h"
#include "front/text.h"

typedef struct {
  const char *text;
  size_t len;
  size_t pos;
  int line;
  int col;
  Token *out;
  size_t count;
  Diag *diag;
  const char *source;
  int generated;
  TriviaList *trivia;
  int content_line;
} Lexer;

static const struct {
  const char *word;
  TokKind kind;
} KEYWORDS[] = {
  {"def", TOK_KW_DEF},
  {"rec", TOK_KW_REC},
  {"fun", TOK_KW_FUN},
  {"family", TOK_KW_FAMILY},
  {"cell", TOK_KW_CELL},
  {"cocell", TOK_KW_COFAMILY},
  {"axiom", TOK_KW_AXIOM},
  {"Type", TOK_KW_TYPE},
  {"Sigma", TOK_KW_SIGMA},
};

const char *tok_kind_name(TokKind kind) {
  switch (kind) {
    case TOK_EOF: return "end of input";
    case TOK_IDENT: return "a name";
    case TOK_NAT: return "a Nat literal";
    case TOK_TEXT: return "a Text literal";
    case TOK_LPAREN: return "'('";
    case TOK_RPAREN: return "')'";
    case TOK_COLON: return "':'";
    case TOK_DEFINE: return "':='";
    case TOK_ARROW: return "'->'";
    case TOK_FATARROW: return "'=>'";
    case TOK_STAR: return "'*'";
    case TOK_BAR: return "'|'";
    case TOK_AT: return "'@'";
    case TOK_TILDE: return "'~'";
    case TOK_MEET: return "'/\\'";
    case TOK_JOIN: return "'\\/'";
    case TOK_LBRACKET: return "'['";
    case TOK_RBRACKET: return "']'";
    case TOK_COMMA: return "','";
    case TOK_KW_CELL: return "'cell'";
    case TOK_KW_COFAMILY: return "'cocell'";
    case TOK_KW_DEF: return "'def'";
    case TOK_KW_REC: return "'rec'";
    case TOK_KW_FUN: return "'fun'";
    case TOK_KW_FAMILY: return "'family'";
    case TOK_KW_AXIOM: return "'axiom'";
    case TOK_KW_TYPE: return "'Type'";
    case TOK_KW_SIGMA: return "'Sigma'";
  }
  return "a token";
}

static int is_digit(char c) {
  return c >= '0' && c <= '9';
}

static int is_ident_start(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_ident_char(char c) {
  return is_ident_start(c) || is_digit(c) || c == '\'';
}

static char peek(const Lexer *lx, size_t ahead) {
  return lx->pos + ahead < lx->len ? lx->text[lx->pos + ahead] : '\0';
}

static void advance(Lexer *lx, size_t width) {
  for (size_t i = 0; i < width && lx->pos < lx->len; i++) {
    int newline = lx->text[lx->pos] == '\n';
    lx->line += newline;
    lx->col = newline ? 1 : lx->col + 1;
    lx->pos++;
  }
}

static Token *push(Lexer *lx, TokKind kind, size_t start, int line, int col) {
  Token *tok = &lx->out[lx->count];
  lx->count++;
  tok->kind = kind;
  tok->text = lx->text + start;
  tok->len = lx->pos - start;
  tok->nat = 0;
  tok->line = line;
  tok->col = col;
  lx->content_line = lx->line;
  return tok;
}

/* Each physical line can contribute one comment or one blank. */
static void note_trivia(Lexer *lx, TriviaKind kind, size_t start, size_t end) {
  if (!lx->trivia) return;
  Trivia *item = &lx->trivia->items[lx->trivia->count++];
  *item = (Trivia){kind, lx->line, lx->count, lx->text + start, end - start};
}

/* Skips white space and `--` comments to the end of the line. */
static void skip_trivia(Lexer *lx) {
  for (;;) {
    char c = peek(lx, 0);
    int space = lx->pos < lx->len && (c == ' ' || c == '\t' || c == '\n' || c == '\r');
    int comment = c == '-' && peek(lx, 1) == '-';
    if (!space && !comment) return;
    if (space) {
      if (c == '\n' && lx->content_line != lx->line)
        note_trivia(lx, TRIVIA_BLANK, lx->pos, lx->pos);
      advance(lx, 1);
      continue;
    }
    size_t start = lx->pos;
    while (lx->pos < lx->len && lx->text[lx->pos] != '\n') advance(lx, 1);
    size_t end = lx->pos;
    while (end > start && lx->text[end - 1] == '\r') --end;
    note_trivia(lx, TRIVIA_COMMENT, start, end);
    lx->content_line = lx->line;
  }
}

static TokKind keyword_kind(const char *text, size_t len) {
  for (size_t i = 0; i < sizeof KEYWORDS / sizeof KEYWORDS[0]; i++) {
    if (strlen(KEYWORDS[i].word) == len && memcmp(KEYWORDS[i].word, text, len) == 0) return KEYWORDS[i].kind;
  }
  return TOK_IDENT;
}

static int lex_ident(Lexer *lx) {
  size_t start = lx->pos;
  int line = lx->line;
  int col = lx->col;
  while (is_ident_char(peek(lx, 0)) || (lx->generated && peek(lx, 0) == '.')) advance(lx, 1);
  push(lx, keyword_kind(lx->text + start, lx->pos - start), start, line, col);
  return 1;
}

static int lex_nat(Lexer *lx) {
  size_t start = lx->pos;
  int line = lx->line;
  int col = lx->col;
  uint64_t value = 0;
  int overflow = 0;
  while (is_digit(peek(lx, 0))) {
    uint64_t digit = (uint64_t)(peek(lx, 0) - '0');
    overflow |= value > (UINT64_MAX - digit) / 10u;
    value = value * 10u + digit;
    advance(lx, 1);
  }
  if (overflow) {
    return diag_fail_at(lx->diag, "LEX_NAT_RANGE", NULL, line, col, "%s:%d:%d: a Nat literal is larger than 2^64 - 1", lx->source, line, col);
  }
  if (is_ident_start(peek(lx, 0))) {
    return diag_fail_at(lx->diag, "LEX_CHAR", NULL, lx->line, lx->col, "%s:%d:%d: a letter follows a Nat literal", lx->source, lx->line, lx->col);
  }
  push(lx, TOK_NAT, start, line, col)->nat = value;
  return 1;
}

static int lex_string(Lexer *lx, Arena *arena) {
  size_t start = lx->pos, used = 0;
  int line = lx->line, col = lx->col;
  TextSpan span;
  StringStatus status = text_string(arena, lx->text + start, lx->len - start, &used, &span);
  if (status != STRING_OK) {
    const char *code = status == STRING_UTF8 ? "LEX_UTF8" : status == STRING_SIZE ? "TEXT_BOUND" :
                       status == STRING_OOM ? "OOM" : "LEX_TEXT";
    const char *what = status == STRING_UTF8 ? "invalid Unicode scalar or UTF-8 sequence" :
                       status == STRING_SIZE ? "Text exceeds 65536 bytes" :
                       status == STRING_OOM ? "no memory for Text" : "invalid or unterminated Text literal";
    return diag_fail_at(lx->diag, code, NULL, line, col, "%s:%d:%d: %s", lx->source, line, col, what);
  }
  advance(lx, used);
  Token *t = push(lx, TOK_TEXT, start, line, col);
  t->text = span.data;
  t->len = span.len;
  return 1;
}

static int lex_symbol(Lexer *lx) {
  size_t start = lx->pos;
  int line = lx->line;
  int col = lx->col;
  char c = peek(lx, 0);
  char next = peek(lx, 1);
  TokKind kind = TOK_EOF;
  size_t width = 1;
  switch (c) {
    case '(': kind = TOK_LPAREN; break;
    case ')': kind = TOK_RPAREN; break;
    case '*': kind = TOK_STAR; break;
    case '|': kind = TOK_BAR; break;
    case '@': kind = TOK_AT; break;
    case '~': kind = TOK_TILDE; break;
    case '[': kind = TOK_LBRACKET; break;
    case ']': kind = TOK_RBRACKET; break;
    case ',': kind = TOK_COMMA; break;
    case '/': kind = next == '\\' ? TOK_MEET : TOK_EOF; width = 2; break;
    case '\\': kind = next == '/' ? TOK_JOIN : TOK_EOF; width = 2; break;
    case ':':
      kind = next == '=' ? TOK_DEFINE : TOK_COLON;
      width = next == '=' ? 2 : 1;
      break;
    case '-':
      kind = next == '>' ? TOK_ARROW : TOK_EOF;
      width = 2;
      break;
    case '=':
      kind = next == '>' ? TOK_FATARROW : TOK_EOF;
      width = 2;
      break;
    default: break;
  }
  if (kind == TOK_EOF) {
    return diag_fail_at(lx->diag, "LEX_CHAR", NULL, line, col, "%s:%d:%d: unexpected byte 0x%02x", lx->source, line, col, (unsigned)(unsigned char)c);
  }
  advance(lx, width);
  push(lx, kind, start, line, col);
  return 1;
}

static int lex_text(Arena *arena, const char *source, const char *text, size_t len, int generated,
                    TokenList *out, TriviaList *trivia, Diag *diag) {
  /* Each token takes at least one byte, and one EOF token follows. */
  if (len > 4194304u) return diag_fail(diag, "LEX_LIMIT", NULL, "%s: input exceeds 4 MiB", source);
  Token *tokens = arena_alloc(arena, (len + 1) * sizeof(Token));
  if (tokens == NULL) return diag_fail(diag, "OOM", NULL, "%s: no memory for the tokens", source);
  if (trivia) {
    size_t lines = 1;
    for (size_t i = 0; i < len; ++i) lines += text[i] == '\n';
    trivia->items = arena_alloc(arena, lines * sizeof *trivia->items);
    trivia->count = 0;
    if (!trivia->items) return diag_fail(diag, "OOM", NULL, "%s: no memory for comment positions", source);
  }
  Lexer lx = {
    .text = text, .len = len, .pos = 0, .line = 1, .col = 1,
    .out = tokens, .count = 0, .diag = diag, .source = source,
    .generated = generated, .trivia = trivia,
  };
  for (;;) {
    skip_trivia(&lx);
    if (lx.pos >= lx.len) break;
    char c = peek(&lx, 0);
    int ok = is_ident_start(c) || (generated && c == '.') ? lex_ident(&lx) :
             is_digit(c) ? lex_nat(&lx) : c == '"' ? lex_string(&lx, arena) : lex_symbol(&lx);
    if (!ok) return 0;
  }
  push(&lx, TOK_EOF, lx.pos, lx.line, lx.col);
  out->items = tokens;
  out->count = lx.count;
  return 1;
}

int lex_source(Arena *arena, const char *source, const char *text, size_t len, TokenList *out, Diag *diag) {
  return lex_text(arena, source, text, len, 0, out, NULL, diag);
}

int lex_source_trivia(Arena *arena, const char *source, const char *text, size_t len,
                      TokenList *out, TriviaList *trivia, Diag *diag) {
  return lex_text(arena, source, text, len, 0, out, trivia, diag);
}

int lex_internal(Arena *arena, const char *source, const char *text, size_t len, TokenList *out, Diag *diag) {
  return lex_text(arena, source, text, len, 1, out, NULL, diag);
}
