#ifndef FS_HANDLERS_H
#define FS_HANDLERS_H

#include <stdatomic.h>
#include <time.h>

#include "util.h"

/* Trạng thái của một kết nối (mỗi kết nối được phục vụ bởi một luồng riêng) */
typedef struct {
    int    fd;
    char   addr[64];                 /* "ip:port" của client                 */
    int    authed;                   /* đã đăng nhập trên kết nối này chưa    */
    char   user[FS_NAME_MAX + 1];
    char   sid[17];                  /* mã phiên                              */
    time_t login_time;
    int    last_code;                /* phục vụ ghi log                       */
    char   last_msg[192];
    char   extra[192];
} conn_t;

extern int        g_idle_timeout;    /* giây; đóng kết nối "treo" quá lâu     */
extern atomic_int g_active_clients;

void *client_thread(void *arg);

#endif
