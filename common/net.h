/*
 * net.h - Tầng truyền dòng (stream) và đóng gói thông điệp (framing) trên TCP.
 *
 * TCP là một DÒNG BYTE liên tục, không giữ ranh giới thông điệp: một lần send()
 * có thể đến bên nhận thành nhiều lần recv(), và nhiều lần send() có thể bị gộp
 * vào một lần recv(). Vì vậy ứng dụng phải tự đóng gói thông điệp.
 *
 * Định dạng frame (TLV - Type / Length / Value):
 *
 *   +--------+----------------------+---------------------------+
 *   | Type   | Length (uint32,      | Payload (Length byte)     |
 *   | 1 byte | big-endian/network)  |                           |
 *   +--------+----------------------+---------------------------+
 */
#ifndef FS_NET_H
#define FS_NET_H

#include <stddef.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/types.h>

#define FS_DEFAULT_PORT  "9000"
#define FS_HDR_LEN       5                /* 1 byte Type + 4 byte Length        */
#define FS_MAX_PAYLOAD   (1u << 20)       /* 1 MiB: chặn frame quá lớn (DoS)    */
#define FS_CHUNK         (64u * 1024)     /* 64 KiB: kích thước khối dữ liệu file */

/* Loại frame (trường Type) */
enum {
    FT_REQ   = 1,   /* yêu cầu  : "LỆNH\narg1\narg2..."                 */
    FT_RES   = 2,   /* phản hồi : "MÃ\nthông điệp\ndòng dữ liệu 1\n..." */
    FT_DATA  = 3,   /* một khối dữ liệu file (nhị phân)                 */
    FT_END   = 4,   /* kết thúc luồng dữ liệu, payload = SHA-256 (hex)  */
    FT_ABORT = 5    /* hủy truyền file giữa chừng                      */
};

typedef struct {
    uint8_t  type;
    uint32_t len;
    char    *data;   /* cấp phát động, luôn có '\0' ở cuối để dùng như chuỗi */
} frame_t;

/* Mã trả về của recv_frame() */
#define FR_OK        1
#define FR_EOF       0    /* bên kia đóng kết nối (recv trả 0)        */
#define FR_ERR      -1    /* lỗi socket / timeout / đóng giữa frame   */
#define FR_TOOBIG   -2    /* Length vượt giới hạn                     */
#define FR_BADTYPE  -3    /* Type không hợp lệ                        */

/* Gửi/nhận ĐỦ số byte: lặp lại vì send()/recv() có thể chỉ xử lý một phần */
ssize_t send_all(int fd, const void *buf, size_t len);
int     recv_all(int fd, void *buf, size_t len);

int  send_frame(int fd, uint8_t type, const void *data, uint32_t len);
int  recv_frame(int fd, frame_t *fr, uint32_t max_len);
void frame_free(frame_t *fr);

/* Tiện ích socket */
int  tcp_listen(const char *bind_addr, const char *port, int backlog,
                char *desc, size_t desclen);
int  tcp_connect(const char *host, const char *port, int timeout_ms,
                 char *desc, size_t desclen);
void sockaddr_to_str(const struct sockaddr *sa, char *out, size_t outlen);
void set_socket_timeout(int fd, int seconds);
void set_tcp_options(int fd);

#endif
