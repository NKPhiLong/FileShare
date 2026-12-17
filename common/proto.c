#include "proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sb_init(sbuf_t *b)
{
    b->p = NULL;
    b->len = b->cap = 0;
}

void sb_free(sbuf_t *b)
{
    free(b->p);
    sb_init(b);
}

void sb_putn(sbuf_t *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 256;
        while (nc < b->len + n + 1) nc *= 2;
        char *np = realloc(b->p, nc);
        if (!np) return;
        b->p = np;
        b->cap = nc;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

void sb_puts(sbuf_t *b, const char *s)
{
    sb_putn(b, s, strlen(s));
}

void sb_printf(sbuf_t *b, const char *fmt, ...)
{
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n < sizeof tmp) {
        sb_putn(b, tmp, (size_t)n);
        return;
    }
    char *big = malloc((size_t)n + 1);
    if (!big) return;
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb_putn(b, big, (size_t)n);
    free(big);
}

int split_lines(char *s, char ***out)
{
    int n = 1;
    for (char *p = s; *p; p++)
        if (*p == '\n') n++;
    char **arr = malloc(sizeof(char *) * (size_t)(n + 1));
    if (!arr) {
        *out = NULL;
        return 0;
    }
    int i = 0;
    arr[i++] = s;
    for (char *p = s; *p; p++) {
        if (*p == '\n') {
            *p = '\0';
            arr[i++] = p + 1;
        }
    }
    arr[i] = NULL;
    *out = arr;
    return n;
}

int send_fields(int fd, uint8_t type, const char *const *f, int n)
{
    sbuf_t b;
    sb_init(&b);
    for (int i = 0; i < n; i++) {
        if (i) sb_putn(&b, "\n", 1);
        sb_puts(&b, f[i] ? f[i] : "");
    }
    int r = send_frame(fd, type, b.p ? b.p : "", (uint32_t)b.len);
    sb_free(&b);
    return r;
}

int send_response(int fd, int code, const char *msg, const char *body)
{
    sbuf_t b;
    sb_init(&b);
    sb_printf(&b, "%d\n%s", code, msg ? msg : "");
    if (body && *body) {
        sb_putn(&b, "\n", 1);
        sb_puts(&b, body);
    }
    int r = send_frame(fd, FT_RES, b.p, (uint32_t)b.len);
    sb_free(&b);
    return r;
}
