#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

int valid_username(const char *s)
{
    size_t n = strlen(s);
    if (n < 3 || n > FS_NAME_MAX) return 0;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)s[i]) && s[i] != '_') return 0;
    return 1;
}

int valid_groupname(const char *s)
{
    size_t n = strlen(s);
    if (n < 1 || n > FS_NAME_MAX || s[0] == '.') return 0;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)s[i]) && s[i] != '_' && s[i] != '-' && s[i] != '.') return 0;
    return 1;
}

int valid_password(const char *s)
{
    size_t n = strlen(s);
    if (n < 4 || n > 64) return 0;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
    return 1;
}

/* Một thành phần tên file/thư mục: không rỗng, không bắt đầu bằng '.'
 * (loại ".", ".." và file ẩn), không chứa '/', '\\' hay ký tự điều khiển. */
int valid_component(const char *s)
{
    size_t n = strlen(s);
    if (n < 1 || n > FS_COMP_MAX || s[0] == '.') return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch < 0x20 || ch == 0x7f || ch == '/' || ch == '\\') return 0;
    }
    return 1;
}

int normalize_path(const char *in, char *out, size_t outsz)
{
    size_t o = 0;
    int depth = 0;
    if (!in || strlen(in) > FS_PATH_MAX || outsz == 0) return -1;
    out[0] = '\0';
    const char *p = in;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        size_t n = (size_t)(p - s);
        char comp[FS_COMP_MAX + 1];
        if (n > FS_COMP_MAX) return -1;
        memcpy(comp, s, n);
        comp[n] = '\0';
        if (!valid_component(comp)) return -1;
        if (++depth > FS_DEPTH_MAX) return -1;
        if (o + n + 2 > outsz) return -1;
        if (o) out[o++] = '/';
        memcpy(out + o, comp, n);
        o += n;
        out[o] = '\0';
    }
    return 0;
}

const char *path_base(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

void path_parent(const char *p, char *out, size_t outsz)
{
    const char *s = strrchr(p, '/');
    if (!s) {
        out[0] = '\0';
        return;
    }
    size_t n = (size_t)(s - p);
    if (n >= outsz) n = outsz - 1;
    memcpy(out, p, n);
    out[n] = '\0';
}

void fmt_size(uint64_t n, char *out, size_t outsz)
{
    const char *u[] = { "B", "KB", "MB", "GB", "TB" };
    double v = (double)n;
    int i = 0;
    while (v >= 1024 && i < 4) {
        v /= 1024;
        i++;
    }
    if (i == 0) snprintf(out, outsz, "%llu B", (unsigned long long)n);
    else snprintf(out, outsz, "%.1f %s", v, u[i]);
}

void fmt_time(time_t t, char *out, size_t outsz)
{
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(out, outsz, "%Y-%m-%d %H:%M:%S", &tm);
}

void hex_encode(const uint8_t *in, size_t n, char *out)
{
    static const char *hx = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2] = hx[in[i] >> 4];
        out[i * 2 + 1] = hx[in[i] & 15];
    }
    out[n * 2] = '\0';
}

int random_bytes(void *buf, size_t n)
{
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return -1;
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, (char *)buf + got, n - got);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            close(fd);
            return -1;
        }
        got += (size_t)r;
    }
    close(fd);
    return 0;
}

double now_sec(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec + tv.tv_usec / 1e6;
}

/* Kích thước file dùng số nguyên 64 bit -> hỗ trợ file > 4 GB */
int parse_u64(const char *s, uint64_t *out)
{
    if (!s || !*s || !isdigit((unsigned char)s[0])) return -1;
    char *end;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno || *end) return -1;
    *out = (uint64_t)v;
    return 0;
}
