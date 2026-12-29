// Shared helpers for the BloodFiles native Windows shims.
#ifndef BLOODFILES_WIN_COMMON_H
#define BLOODFILES_WIN_COMMON_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE

#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wchar.h>

static wchar_t *bf_utf8_to_wide(const uint8_t *s, size_t n) {
    if (!s) n = 0;
    int chars = MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)n, NULL, 0);
    wchar_t *out = (wchar_t *)malloc(((size_t)(chars > 0 ? chars : 0) + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    if (chars > 0) MultiByteToWideChar(CP_UTF8, 0, (const char *)s, (int)n, out, chars);
    out[chars > 0 ? chars : 0] = 0;
    return out;
}

static wchar_t *bf_utf8z_to_wide(const uint8_t *s, size_t n) {
    return bf_utf8_to_wide(s, n);
}

static char *bf_wide_to_utf8_alloc(const wchar_t *w, int *out_len) {
    if (!w) { if (out_len) *out_len = 0; return NULL; }
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) { if (out_len) *out_len = 0; return NULL; }
    char *out = (char *)malloc((size_t)n);
    if (!out) { if (out_len) *out_len = 0; return NULL; }
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL);
    if (out_len) *out_len = n - 1;
    return out;
}

static int bf_wide_to_utf8_buf(const wchar_t *w, uint8_t *out, size_t cap) {
    if (!w) return 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return 0;
    if ((size_t)n > cap) return -2;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, (char *)out, n, NULL, NULL);
    return n - 1;
}

// ---------------------------------------------------------------------------
// Growable byte buffer with JSON helpers
// ---------------------------------------------------------------------------

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} bf_buf;

static void bf_buf_init(bf_buf *b) { b->data = NULL; b->len = 0; b->cap = 0; }
static void bf_buf_free(bf_buf *b) { free(b->data); b->data = NULL; b->len = 0; b->cap = 0; }

static void bf_buf_reserve(bf_buf *b, size_t extra) {
    size_t need = b->len + extra + 1;
    if (need <= b->cap) return;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < need) cap *= 2;
    char *p = (char *)realloc(b->data, cap);
    if (!p) return;
    b->data = p;
    b->cap = cap;
}

static void bf_buf_append_n(bf_buf *b, const char *s, size_t n) {
    bf_buf_reserve(b, n);
    if (!b->data) return;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = 0;
}

static void bf_buf_append(bf_buf *b, const char *s) {
    if (s) bf_buf_append_n(b, s, strlen(s));
}

static void bf_buf_append_ch(bf_buf *b, char c) {
    bf_buf_reserve(b, 1);
    if (!b->data) return;
    b->data[b->len++] = c;
    b->data[b->len] = 0;
}

static void bf_buf_append_u64(bf_buf *b, uint64_t v) {
    char tmp[32];
    int n = snprintf(tmp, sizeof tmp, "%llu", (unsigned long long)v);
    bf_buf_append_n(b, tmp, (size_t)n);
}

static void bf_buf_append_i64(bf_buf *b, int64_t v) {
    char tmp[32];
    int n = snprintf(tmp, sizeof tmp, "%lld", (long long)v);
    bf_buf_append_n(b, tmp, (size_t)n);
}

static void bf_buf_append_bool(bf_buf *b, int v) {
    bf_buf_append(b, v ? "true" : "false");
}

static void bf_buf_append_json_str(bf_buf *b, const char *s) {
    if (!s) { bf_buf_append(b, "\"\""); return; }
    bf_buf_append_ch(b, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        switch (c) {
            case '"': bf_buf_append(b, "\\\""); break;
            case '\\': bf_buf_append(b, "\\\\"); break;
            case '\b': bf_buf_append(b, "\\b"); break;
            case '\f': bf_buf_append(b, "\\f"); break;
            case '\n': bf_buf_append(b, "\\n"); break;
            case '\r': bf_buf_append(b, "\\r"); break;
            case '\t': bf_buf_append(b, "\\t"); break;
            default:
                if (c < 0x20) {
                    char esc[8];
                    snprintf(esc, sizeof esc, "\\u%04x", (unsigned)c);
                    bf_buf_append(b, esc);
                } else {
                    bf_buf_append_ch(b, (char)c);
                }
        }
    }
    bf_buf_append_ch(b, '"');
}

static void bf_buf_append_wide_json_str(bf_buf *b, const wchar_t *w) {
    int n = 0;
    char *u = bf_wide_to_utf8_alloc(w, &n);
    bf_buf_append_json_str(b, u ? u : "");
    free(u);
}

static void bf_buf_key_str(bf_buf *b, const char *key, const char *val) {
    bf_buf_append_json_str(b, key);
    bf_buf_append_ch(b, ':');
    bf_buf_append_json_str(b, val);
}

static void bf_buf_key_wide(bf_buf *b, const char *key, const wchar_t *val) {
    bf_buf_append_json_str(b, key);
    bf_buf_append_ch(b, ':');
    bf_buf_append_wide_json_str(b, val);
}

static void bf_buf_key_u64(bf_buf *b, const char *key, uint64_t val) {
    bf_buf_append_json_str(b, key);
    bf_buf_append_ch(b, ':');
    bf_buf_append_u64(b, val);
}

static void bf_buf_key_i64(bf_buf *b, const char *key, int64_t val) {
    bf_buf_append_json_str(b, key);
    bf_buf_append_ch(b, ':');
    bf_buf_append_i64(b, val);
}

static void bf_buf_key_bool(bf_buf *b, const char *key, int val) {
    bf_buf_append_json_str(b, key);
    bf_buf_append_ch(b, ':');
    bf_buf_append_bool(b, val);
}

static int32_t bf_copy_out(bf_buf *b, uint8_t *out, size_t cap) {
    if (b->len == 0) return 0;
    if (b->len > cap) return -2;
    if (out && cap > 0) {
        memcpy(out, b->data, b->len);
    }
    return (int32_t)b->len;
}

// ---------------------------------------------------------------------------
// Time and path helpers
// ---------------------------------------------------------------------------

#define BF_EPOCH_DIFF_MS 11644473600000ULL

static int64_t bf_filetime_to_ms(FILETIME ft) {
    uint64_t v = ((uint64_t)ft.dwHighDateTime << 32) | (uint64_t)ft.dwLowDateTime;
    if (v == 0) return 0;
    uint64_t ms = v / 10000ULL;
    if (ms < BF_EPOCH_DIFF_MS) return 0;
    return (int64_t)(ms - BF_EPOCH_DIFF_MS);
}

static FILETIME bf_ms_to_filetime(int64_t ms) {
    FILETIME ft;
    uint64_t v = (uint64_t)(ms + (int64_t)BF_EPOCH_DIFF_MS) * 10000ULL;
    ft.dwLowDateTime = (DWORD)(v & 0xFFFFFFFFULL);
    ft.dwHighDateTime = (DWORD)(v >> 32);
    return ft;
}

// Prefix an absolute path with \\?\ (or \\?\UNC\) so Win32 accepts long paths.
static wchar_t *bf_long_wide(const wchar_t *path) {
    if (!path || !path[0]) {
        wchar_t *empty = (wchar_t *)malloc(sizeof(wchar_t));
        if (empty) empty[0] = 0;
        return empty;
    }
    if (wcsncmp(path, L"\\\\?\\", 4) == 0) {
        size_t n = wcslen(path);
        wchar_t *copy = (wchar_t *)malloc((n + 1) * sizeof(wchar_t));
        if (copy) wcscpy(copy, path);
        return copy;
    }
    int is_unc = (path[0] == L'\\' && path[1] == L'\\');
    int is_abs = ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) && path[1] == L':';
    if (!is_unc && !is_abs) {
        size_t n = wcslen(path);
        wchar_t *copy = (wchar_t *)malloc((n + 1) * sizeof(wchar_t));
        if (copy) wcscpy(copy, path);
        return copy;
    }
    size_t n = wcslen(path);
    const wchar_t *prefix = is_unc ? L"\\\\?\\UNC\\" : L"\\\\?\\";
    const wchar_t *body = is_unc ? path + 2 : path;
    size_t pn = wcslen(prefix);
    size_t bn = wcslen(body);
    wchar_t *out = (wchar_t *)malloc((pn + bn + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    wcscpy(out, prefix);
    wcscat(out, body);
    return out;
}

// Strip a leading \\?\ or \\?\UNC\ prefix for display.
static void bf_strip_long_prefix(const wchar_t *in, wchar_t *out, size_t cap) {
    if (!in) { if (cap) out[0] = 0; return; }
    if (wcsncmp(in, L"\\\\?\\UNC\\", 8) == 0) {
        _snwprintf(out, cap, L"\\\\%ls", in + 8);
    } else if (wcsncmp(in, L"\\\\?\\", 4) == 0) {
        _snwprintf(out, cap, L"%ls", in + 4);
    } else {
        _snwprintf(out, cap, L"%ls", in);
    }
    out[cap - 1] = 0;
}

static const char *bf_attr_kind(DWORD attrs) {
    return (attrs & FILE_ATTRIBUTE_DIRECTORY) ? "folder" : "file";
}

#endif
