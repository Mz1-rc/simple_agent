/* util.h - small helpers: memory, byte buffers, UTF-8, files.
 *
 * Everything is UTF-8 on the inside; Win32 wide-string conversions are only
 * used where the platform demands them.
 */
#ifndef SA_UTIL_H
#define SA_UTIL_H

#include <stddef.h>

#define SA_MAX_PATH 32768

/* ---------- memory (aborts on OOM: a coding agent has nowhere to recover) -- */
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t size);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);

/* ---------- growable byte buffer ------------------------------------------ */
typedef struct {
    char *data; /* always NUL-terminated after sb_cstr()/sb_take() */
    size_t len;
    size_t cap;
} StrBuf;

void sb_init(StrBuf *b);
void sb_free(StrBuf *b);
void sb_reset(StrBuf *b);
void sb_add(StrBuf *b, const void *data, size_t n);
void sb_puts(StrBuf *b, const char *s);
void sb_putc(StrBuf *b, char c);
void sb_printf(StrBuf *b, const char *fmt, ...);
const char *sb_cstr(StrBuf *b); /* NUL-terminates, keeps ownership */
char *sb_take(StrBuf *b);       /* hands over the buffer and resets *b */

/* ---------- UTF-8 --------------------------------------------------------- */
/* 1 if the whole buffer is valid UTF-8, else 0 and *bad_off = first bad byte. */
int utf8_valid(const char *s, size_t n, size_t *bad_off);
/* Code point count; malformed bytes each count as one. */
size_t utf8_len(const char *s);
/* Byte offset just past the first `chars` code points (clamped). */
size_t utf8_off(const char *s, size_t chars);
/* Copies at most `chars` code points (never splits a sequence). */
char *utf8_prefix(const char *s, size_t chars);
/* Replaces malformed bytes with U+FFFD; returns a malloc'ed copy. */
char *utf8_sanitize(const char *s, size_t n, size_t *out_len);

/* ---------- line splitting (handles common Unicode line separators) -------- */
typedef struct {
    size_t off;
    size_t len;
} Line;

Line *split_lines(const char *s, size_t n, size_t *count);

/* ---------- strings ------------------------------------------------------- */
int str_starts_with(const char *s, const char *prefix);
int str_ends_with(const char *s, const char *suffix);
int str_ieq(const char *a, const char *b);
char *str_trim_dup(const char *s);
size_t str_count(const char *hay, size_t hay_len, const char *needle);
/* Replaces `all`? every non-overlapping hit : the first one. */
char *str_replace(const char *hay, size_t hay_len, const char *needle,
                  const char *repl, int all, size_t *out_len);
/* Lowercases ASCII in place. */
void str_tolower(char *s);

/* ---------- Windows glue (the app only targets Win32) --------------------- */
#ifdef _WIN32
#include <windows.h>

wchar_t *u8_to_wide(const char *s);
wchar_t *u8_to_wide_n(const char *s, size_t n);
char *wide_to_u8(const wchar_t *s);
char *wide_to_u8_n(const wchar_t *s, size_t n);
/* Directory containing the running executable (no trailing separator). */
char *app_dir(void);
/* "message (code N)" for a GetLastError() value. */
char *win32_error_text(DWORD code);
double now_seconds(void);

/* ---------- files --------------------------------------------------------- */
int read_file_all(const char *path, char **out, size_t *len, char **err);
int write_file_all(const char *path, const char *data, size_t len, char **err);
/* Creates every missing parent directory of `path`. */
int mkdirs_for_file(const char *path, char **err);
int path_is_dir(const char *path);
int path_exists(const char *path);
/* Absolute, normalized path with backslashes and no trailing separator. */
char *path_absolute(const char *path);
#endif

#endif
