/*
 * proto.h - Tầng thông điệp của giao thức FileShare/1.0 (nằm trên framing TLV).
 *
 *   Yêu cầu  (FT_REQ): LỆNH \n tham_số_1 \n tham_số_2 ...
 *   Phản hồi (FT_RES): MÃ \n thông_điệp \n dòng_dữ_liệu_1 \n ...
 *                      (các cột trong một dòng dữ liệu phân cách bằng TAB)
 */
#ifndef FS_PROTO_H
#define FS_PROTO_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "net.h"

#define FS_PROTO_NAME   "FileShare/1.0"

/* Mã trạng thái (lấy cảm hứng từ HTTP/FTP) */
#define ST_READY       150   /* sẵn sàng truyền dữ liệu file              */
#define ST_OK          200
#define ST_BADREQ      400   /* sai cú pháp / tham số                     */
#define ST_UNAUTH      401   /* chưa đăng nhập / sai thông tin đăng nhập  */
#define ST_FORBIDDEN   403   /* không đủ quyền                            */
#define ST_NOTFOUND    404
#define ST_CONFLICT    409   /* đã tồn tại / trạng thái xung đột          */
#define ST_TOOLARGE    413   /* frame vượt giới hạn                       */
#define ST_CHECKSUM    422   /* SHA-256 không khớp                        */
#define ST_LOCKED      423   /* tài khoản tạm khóa                        */
#define ST_ABORTED     499   /* truyền file bị hủy                        */
#define ST_SERVERERR   500
#define ST_BUSY        503   /* server quá tải                            */
#define ST_NOSPACE     507   /* hết dung lượng đĩa                        */

/* Bộ đệm chuỗi động */
typedef struct {
    char  *p;
    size_t len, cap;
} sbuf_t;

void sb_init(sbuf_t *b);
void sb_free(sbuf_t *b);
void sb_putn(sbuf_t *b, const char *s, size_t n);
void sb_puts(sbuf_t *b, const char *s);
void sb_printf(sbuf_t *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* Tách chuỗi theo '\n' (sửa tại chỗ). Trả số trường; *out cấp phát động (caller free). */
int split_lines(char *s, char ***out);

/* Gửi một frame có payload là các trường nối với nhau bằng '\n' */
int send_fields(int fd, uint8_t type, const char *const *f, int n);

/* Gửi phản hồi: "code\nmsg[\nbody]" */
int send_response(int fd, int code, const char *msg, const char *body);

#endif
