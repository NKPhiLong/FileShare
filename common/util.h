#ifndef FS_UTIL_H
#define FS_UTIL_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define FS_NAME_MAX   32      /* tên tài khoản / tên nhóm         */
#define FS_COMP_MAX   200     /* độ dài một thành phần đường dẫn  */
#define FS_PATH_MAX   1024    /* độ dài đường dẫn trong nhóm      */
#define FS_DEPTH_MAX  32      /* số cấp thư mục tối đa            */

int  valid_username(const char *s);
int  valid_groupname(const char *s);
int  valid_password(const char *s);
int  valid_component(const char *s);

/* Chuẩn hoá đường dẫn trong nhóm: "/a//b/" -> "a/b", gốc -> "".
 * Từ chối "..", ".", tên ẩn, ký tự điều khiển... => chống path traversal. */
int  normalize_path(const char *in, char *out, size_t outsz);
const char *path_base(const char *p);
void path_parent(const char *p, char *out, size_t outsz);

void fmt_size(uint64_t n, char *out, size_t outsz);
void fmt_time(time_t t, char *out, size_t outsz);
void hex_encode(const uint8_t *in, size_t n, char *out);
int  random_bytes(void *buf, size_t n);
double now_sec(void);
int  parse_u64(const char *s, uint64_t *out);

#endif
