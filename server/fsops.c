/*
 * fsops.c - Thao tác hệ thống file phía server (xóa/sao chép đệ quy, liệt kê).
 * Dùng lstat() để không đi theo symbolic link ra ngoài thư mục nhóm.
 */
#include "fsops.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int fs_exists(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

int fs_is_dir(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int fs_rm_rf(const char *path)
{
    struct stat st;
    if (lstat(path, &st) < 0) return -1;
    if (!S_ISDIR(st.st_mode)) return unlink(path);

    DIR *d = opendir(path);
    if (!d) return -1;
    struct dirent *e;
    int rc = 0;
    char *child = malloc(PATH_MAX);
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(child, PATH_MAX, "%s/%s", path, e->d_name);
        if (fs_rm_rf(child) < 0) rc = -1;
    }
    free(child);
    closedir(d);
    if (rmdir(path) < 0) rc = -1;
    return rc;
}

static int copy_file(const char *src, const char *dst)
{
    int in = open(src, O_RDONLY);
    if (in < 0) return -1;
    /* O_EXCL: tạo mới nguyên tử, thất bại nếu đích đã tồn tại */
    int out = open(dst, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (out < 0) {
        close(in);
        return -1;
    }
    char *buf = malloc(64 * 1024);
    int rc = 0;
    for (;;) {
        ssize_t n = read(in, buf, 64 * 1024);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            if (n < 0) rc = -1;
            break;
        }
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(out, buf + off, (size_t)(n - off));
            if (w < 0) {
                if (errno == EINTR) continue;
                rc = -1;
                break;
            }
            off += w;
        }
        if (rc) break;
    }
    free(buf);
    close(in);
    if (close(out) < 0) rc = -1;
    if (rc) unlink(dst);
    return rc;
}

int fs_copy_rec(const char *src, const char *dst)
{
    struct stat st;
    if (lstat(src, &st) < 0) return -1;
    if (S_ISREG(st.st_mode)) return copy_file(src, dst);
    if (!S_ISDIR(st.st_mode)) return 0;              /* bỏ qua symlink, socket... */

    if (mkdir(dst, 0755) < 0) return -1;
    DIR *d = opendir(src);
    if (!d) return -1;
    struct dirent *e;
    int rc = 0;
    char *s = malloc(PATH_MAX), *t = malloc(PATH_MAX);
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(s, PATH_MAX, "%s/%s", src, e->d_name);
        snprintf(t, PATH_MAX, "%s/%s", dst, e->d_name);
        if (fs_copy_rec(s, t) < 0) rc = -1;
    }
    free(s);
    free(t);
    closedir(d);
    return rc;
}

typedef struct {
    char     name[256];
    int      is_dir;
    uint64_t size;
    time_t   mtime;
} entry_t;

static int cmp_entry(const void *a, const void *b)
{
    const entry_t *x = a, *y = b;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;   /* thư mục trước */
    return strcmp(x->name, y->name);
}

/* Mỗi dòng: LOẠI(D/F) \t KÍCH_THƯỚC \t MTIME(epoch) \t TÊN */
int fs_list(const char *dir, sbuf_t *out, int *count)
{
    DIR *d = opendir(dir);
    if (!d) return -1;
    entry_t *arr = NULL;
    int n = 0, cap = 0;
    struct dirent *e;
    char *p = malloc(PATH_MAX);
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;                 /* ẩn ".", "..", file ẩn */
        struct stat st;
        snprintf(p, PATH_MAX, "%s/%s", dir, e->d_name);
        if (lstat(p, &st) < 0) continue;
        if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 32;
            arr = realloc(arr, sizeof(entry_t) * (size_t)cap);
        }
        snprintf(arr[n].name, sizeof arr[n].name, "%s", e->d_name);
        arr[n].is_dir = S_ISDIR(st.st_mode);
        arr[n].size = arr[n].is_dir ? 0 : (uint64_t)st.st_size;
        arr[n].mtime = st.st_mtime;
        n++;
    }
    free(p);
    closedir(d);
    if (n > 1) qsort(arr, (size_t)n, sizeof(entry_t), cmp_entry);
    for (int i = 0; i < n; i++) {
        if (i) sb_putn(out, "\n", 1);
        sb_printf(out, "%c\t%llu\t%lld\t%s", arr[i].is_dir ? 'D' : 'F',
                  (unsigned long long)arr[i].size, (long long)arr[i].mtime, arr[i].name);
    }
    free(arr);
    *count = n;
    return 0;
}
