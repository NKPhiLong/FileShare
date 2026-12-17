#ifndef FS_FSOPS_H
#define FS_FSOPS_H

#include "proto.h"

int fs_rm_rf(const char *path);                       /* xóa đệ quy           */
int fs_copy_rec(const char *src, const char *dst);    /* sao chép đệ quy      */
int fs_list(const char *dir, sbuf_t *out, int *count);/* liệt kê thư mục      */
int fs_is_dir(const char *path);
int fs_exists(const char *path);

#endif
