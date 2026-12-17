/*
 * fs_server - Server ứng dụng chia sẻ file FileShare.
 *
 * Mô hình vào/ra: luồng chính chờ kết nối mới bằng poll() + accept();
 * mỗi kết nối được giao cho một luồng (thread-per-connection) dùng socket
 * blocking có timeout. Dữ liệu dùng chung được bảo vệ bằng mutex.
 */
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "db.h"
#include "handlers.h"
#include "log.h"
#include "net.h"
#include "proto.h"

static volatile sig_atomic_t g_running = 1;

static void on_signal(int sig)
{
    (void)sig;
    g_running = 0;
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "Cách dùng: %s [-p cổng] [-b địa_chỉ] [-d thư_mục_dữ_liệu] [-m số_client_tối_đa]\n"
            "               [-t idle_timeout_giây] [-q]\n"
            "  -p  cổng lắng nghe (mặc định %s)\n"
            "  -b  địa chỉ bind (mặc định: mọi địa chỉ IPv4 + IPv6)\n"
            "  -d  thư mục dữ liệu (mặc định server_data)\n"
            "  -m  số kết nối đồng thời tối đa (mặc định 128)\n"
            "  -t  đóng kết nối không hoạt động sau N giây (mặc định 600)\n"
            "  -q  không in log ra màn hình (vẫn ghi file)\n",
            prog, FS_DEFAULT_PORT);
}

int main(int argc, char **argv)
{
    const char *port = FS_DEFAULT_PORT, *bind_addr = NULL, *datadir = "server_data";
    int max_clients = 128, quiet = 0, opt;

    while ((opt = getopt(argc, argv, "p:b:d:m:t:qh")) != -1) {
        switch (opt) {
        case 'p': port = optarg; break;
        case 'b': bind_addr = optarg; break;
        case 'd': datadir = optarg; break;
        case 'm': max_clients = atoi(optarg); break;
        case 't': g_idle_timeout = atoi(optarg); break;
        case 'q': quiet = 1; break;
        default: usage(argv[0]); return opt == 'h' ? 0 : 1;
        }
    }

    /* Ghi vào socket đã bị đóng sinh SIGPIPE (mặc định giết tiến trình) -> bỏ qua,
     * thay vào đó send() trả lỗi EPIPE và ta xử lý như mất kết nối. */
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if (db_init(datadir) < 0) return 1;
    char logpath[PATH_MAX];
    snprintf(logpath, sizeof logpath, "%s/server.log", datadir);
    if (log_open(logpath, !quiet) < 0) {
        perror(logpath);
        return 1;
    }

    char desc[128];
    int lfd = tcp_listen(bind_addr, port, 64, desc, sizeof desc);
    if (lfd < 0) {
        fprintf(stderr, "Không mở được cổng %s: %s\n", port, strerror(errno));
        return 1;
    }
    log_write("SERVER START %s lắng nghe tại %s (dữ liệu: %s, tối đa %d kết nối, idle %ds)",
              FS_PROTO_NAME, desc, datadir, max_clients, g_idle_timeout);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 1u << 20);

    while (g_running) {
        /* poll() có timeout để vòng lặp kiểm tra cờ g_running (tắt server êm) */
        struct pollfd p = { .fd = lfd, .events = POLLIN, .revents = 0 };
        int r = poll(&p, 1, 500);
        if (r <= 0) continue;

        struct sockaddr_storage ss;
        socklen_t sl = sizeof ss;
        int cfd = accept(lfd, (struct sockaddr *)&ss, &sl);
        if (cfd < 0) {
            if (errno != EINTR && errno != ECONNABORTED)
                log_write("accept() lỗi: %s", strerror(errno));
            continue;
        }
        char addr[64];
        sockaddr_to_str((struct sockaddr *)&ss, addr, sizeof addr);

        if (atomic_load(&g_active_clients) >= max_clients) {
            send_response(cfd, ST_BUSY, "Server đang quá tải, vui lòng thử lại sau", NULL);
            close(cfd);
            log_write("[%s] TỪ CHỐI: đã đạt %d kết nối", addr, max_clients);
            continue;
        }

        conn_t *c = calloc(1, sizeof *c);
        c->fd = cfd;
        snprintf(c->addr, sizeof c->addr, "%s", addr);
        atomic_fetch_add(&g_active_clients, 1);
        pthread_t th;
        if (pthread_create(&th, &attr, client_thread, c) != 0) {
            atomic_fetch_sub(&g_active_clients, 1);
            send_response(cfd, ST_BUSY, "Server không tạo được luồng xử lý", NULL);
            close(cfd);
            free(c);
        }
    }

    log_write("SERVER STOP: nhận tín hiệu dừng, đóng socket lắng nghe (%d kết nối đang mở)",
              atomic_load(&g_active_clients));
    close(lfd);
    pthread_mutex_lock(&g_db);
    db_save_all();
    pthread_mutex_unlock(&g_db);
    log_close();
    return 0;
}
