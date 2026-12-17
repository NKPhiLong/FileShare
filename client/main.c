/*
 * fs_client - Client dòng lệnh của ứng dụng chia sẻ file FileShare.
 * Gõ "help" để xem danh sách lệnh.
 */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "net.h"
#include "proto.h"
#include "sha256.h"
#include "util.h"

static int  g_fd = -1;
static char g_host[256] = "127.0.0.1";
static char g_port[16] = FS_DEFAULT_PORT;
static char g_user[FS_NAME_MAX + 1];
static char g_group[FS_NAME_MAX + 1];
static char g_cwd[FS_PATH_MAX + 1];
static int  g_tty;
static volatile sig_atomic_t g_intr;

static void on_sigint(int s)
{
    (void)s;
    g_intr = 1;   /* chỉ đặt cờ; vòng lặp truyền file sẽ kiểm tra và gửi ABORT */
}

/* ======================================================================== */
/* Gửi yêu cầu / nhận phản hồi                                               */
/* ======================================================================== */

typedef struct {
    int    code;
    char  *msg;
    char **lines;
    int    nlines;
    char  *raw;
    char **all;
} resp_t;

static void resp_free(resp_t *r)
{
    free(r->all);
    free(r->raw);
    memset(r, 0, sizeof *r);
}

static void conn_lost(void)
{
    if (g_fd >= 0) close(g_fd);
    g_fd = -1;
    g_user[0] = g_group[0] = g_cwd[0] = '\0';
    printf("!! Mất kết nối tới server. Dùng lệnh 'connect' để kết nối lại.\n");
}

static int read_resp(resp_t *r)
{
    frame_t fr;
    memset(r, 0, sizeof *r);
    int rc = recv_frame(g_fd, &fr, FS_MAX_PAYLOAD);
    if (rc != FR_OK) {
        conn_lost();
        return -1;
    }
    if (fr.type != FT_RES) {
        printf("!! Sai giao thức: nhận frame loại %d thay vì phản hồi\n", fr.type);
        frame_free(&fr);
        conn_lost();
        return -1;
    }
    r->raw = fr.data;
    int n = split_lines(fr.data, &r->all);
    r->code = atoi(r->all[0]);
    r->msg = n > 1 ? r->all[1] : "";
    r->lines = r->all + (n > 2 ? 2 : n);
    r->nlines = n > 2 ? n - 2 : 0;
    return 0;
}

static int request_v(resp_t *r, const char **f, int n)
{
    if (g_fd < 0) {
        printf("Chưa kết nối tới server (dùng lệnh 'connect').\n");
        return -1;
    }
    if (send_fields(g_fd, FT_REQ, f, n) < 0) {
        conn_lost();
        return -1;
    }
    return read_resp(r);
}

#define ARGS(...) (const char *[]){ __VA_ARGS__ }, \
                  (int)(sizeof((const char *[]){ __VA_ARGS__ }) / sizeof(const char *))
#define REQ(r, ...) request_v((r), ARGS(__VA_ARGS__))

static void show(const resp_t *r)
{
    if (r->code >= 200 && r->code < 300) printf("[OK] %s\n", r->msg);
    else if (r->code == ST_ABORTED) printf("[TẠM DỪNG] %s\n", r->msg);
    else printf("[LỖI %d] %s\n", r->code, r->msg);
}

static int run_simple(const char **f, int n)
{
    resp_t r;
    if (request_v(&r, f, n) < 0) return -1;
    show(&r);
    int code = r.code;
    resp_free(&r);
    return code;
}
#define SIMPLE(...) run_simple(ARGS(__VA_ARGS__))

static int do_connect(void)
{
    char desc[128];
    resp_t r;
    if (g_fd >= 0) close(g_fd);
    g_fd = tcp_connect(g_host, g_port, 5000, desc, sizeof desc);
    if (g_fd < 0) {
        printf("Không kết nối được tới %s:%s (%s)\n", g_host, g_port, strerror(errno));
        return -1;
    }
    set_tcp_options(g_fd);
    set_socket_timeout(g_fd, 300);
    if (read_resp(&r) < 0) return -1;                 /* lời chào của server */
    if (r.code != ST_OK) {
        printf("Server từ chối kết nối: [%d] %s\n", r.code, r.msg);
        resp_free(&r);
        close(g_fd);
        g_fd = -1;
        return -1;
    }
    printf("Đã kết nối tới %s - %s\n", desc, r.msg);
    resp_free(&r);
    g_user[0] = g_group[0] = g_cwd[0] = '\0';
    return 0;
}

/* ======================================================================== */
/* Tiện ích                                                                  */
/* ======================================================================== */

static int split_tab(char *s, char **cols, int max)
{
    int n = 0;
    cols[n++] = s;
    for (char *p = s; *p && n < max; p++) {
        if (*p == '\t') {
            *p = '\0';
            cols[n++] = p + 1;
        }
    }
    for (int i = n; i < max; i++) cols[i] = "";
    return n;
}

static const char *epoch_str(const char *s, char *buf, size_t n)
{
    fmt_time((time_t)atoll(s), buf, n);
    return buf;
}

/* Tách dòng lệnh thành các đối số, hỗ trợ "ngoặc kép", 'ngoặc đơn' và \ */
static int tokenize(char *line, char **argv, int max)
{
    int argc = 0;
    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || argc >= max) break;
        char *o = p;
        argv[argc++] = o;
        char q = 0;
        while (*p) {
            if (q && *p == q) { q = 0; p++; continue; }
            if (!q && (*p == '"' || *p == '\'')) { q = *p++; continue; }
            if (!q && (*p == ' ' || *p == '\t')) { p++; break; }
            if (*p == '\\' && p[1] && q != '\'') p++;
            *o++ = *p++;
        }
        *o = '\0';
    }
    return argc;
}

/* Ghép đường dẫn tương đối với thư mục hiện tại, xử lý "." và ".." phía client */
static int resolve(const char *in, char *out, size_t outsz)
{
    char tmp[FS_PATH_MAX * 2 + 4];
    char *parts[FS_DEPTH_MAX * 4];
    int np = 0;
    if (in[0] == '/') snprintf(tmp, sizeof tmp, "%s", in);
    else snprintf(tmp, sizeof tmp, "%s/%s", g_cwd, in);
    char *save = NULL;
    for (char *t = strtok_r(tmp, "/", &save); t; t = strtok_r(NULL, "/", &save)) {
        if (!strcmp(t, ".")) continue;
        if (!strcmp(t, "..")) {
            if (np) np--;
            continue;
        }
        if (np >= (int)(sizeof parts / sizeof parts[0])) return -1;
        parts[np++] = t;
    }
    size_t o = 0;
    out[0] = '\0';
    for (int i = 0; i < np; i++) {
        size_t l = strlen(parts[i]);
        if (o + l + 2 > outsz) return -1;
        if (o) out[o++] = '/';
        memcpy(out + o, parts[i], l);
        o += l;
        out[o] = '\0';
    }
    return 0;
}

static int need_group(void)
{
    if (!g_group[0]) {
        printf("Hãy chọn nhóm làm việc trước: use <tên_nhóm>\n");
        return -1;
    }
    return 0;
}

static int write_all_fd(int fd, const char *p, size_t n)
{
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int hash_local_prefix(int fd, uint64_t len, sha256_ctx *h)
{
    char *buf = malloc(FS_CHUNK);
    uint64_t off = 0;
    while (off < len) {
        size_t want = len - off > FS_CHUNK ? FS_CHUNK : (size_t)(len - off);
        ssize_t r = pread(fd, buf, want, (off_t)off);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) {
            free(buf);
            return -1;
        }
        sha256_update(h, buf, (size_t)r);
        off += (uint64_t)r;
    }
    free(buf);
    return 0;
}

/* Thanh tiến trình: done/total, tốc độ tính trên phần truyền trong lần này */
static void progress(uint64_t done, uint64_t total, uint64_t moved, double t0, int final)
{
    static double last;
    double now = now_sec();
    if (!final && (now - last < 0.1 || !g_tty)) return;
    last = now;
    double pct = total ? (double)done * 100.0 / (double)total : 100.0;
    double el = now - t0;
    double mbps = el > 0 ? (double)moved / el / 1048576.0 : 0;
    char a[32], b[32];
    fmt_size(done, a, sizeof a);
    fmt_size(total, b, sizeof b);
    int w = 30, fill = (int)(pct / 100.0 * w);
    if (g_tty)
        printf("\r  [%.*s%.*s] %5.1f%%  %s / %s  %.1f MB/s   ", fill,
               "##############################", w - fill, "..............................",
               pct, a, b, mbps);
    if (final) {
        char m[32];
        fmt_size(moved, m, sizeof m);
        printf("%s  Đã truyền %s trong %.2f giây (%.1f MB/s), tổng %s / %s\n", g_tty ? "\n" : "", m, el,
               mbps, a, b);
    }
    fflush(stdout);
}

static void read_password(const char *prompt, char *out, size_t n)
{
    struct termios old, nw;
    printf("%s", prompt);
    fflush(stdout);
    int tty = tcgetattr(STDIN_FILENO, &old) == 0;
    if (tty) {
        nw = old;
        nw.c_lflag &= ~(tcflag_t)ECHO;               /* không hiện mật khẩu */
        tcsetattr(STDIN_FILENO, TCSANOW, &nw);
    }
    if (!fgets(out, (int)n, stdin)) out[0] = '\0';
    if (tty) {
        tcsetattr(STDIN_FILENO, TCSANOW, &old);
        printf("\n");
    }
    out[strcspn(out, "\r\n")] = '\0';
}

static const char *role_vi(const char *r)
{
    if (!strcmp(r, "leader")) return "trưởng nhóm";
    if (!strcmp(r, "member")) return "thành viên";
    if (!strcmp(r, "requested")) return "đã xin vào (chờ duyệt)";
    if (!strcmp(r, "invited")) return "được mời (chờ bạn đồng ý)";
    return "-";
}

/* ======================================================================== */
/* Các lệnh                                                                  */
/* ======================================================================== */

static void cmd_help(void)
{
    printf(
        "Tài khoản:\n"
        "  register <user> <pass>       Đăng ký tài khoản mới\n"
        "  login <user> [pass]          Đăng nhập (bỏ trống pass để nhập ẩn)\n"
        "  logout | whoami              Đăng xuất | xem thông tin phiên\n"
        "  passwd <cũ> <mới>            Đổi mật khẩu\n"
        "Nhóm:\n"
        "  groups                       Liệt kê tất cả nhóm và vai trò của bạn\n"
        "  create <nhóm>                Tạo nhóm (bạn là trưởng nhóm)\n"
        "  join <nhóm>                  Xin tham gia nhóm\n"
        "  requests [nhóm]              (Trưởng nhóm) xem yêu cầu tham gia\n"
        "  approve|reject <nhóm> <user> (Trưởng nhóm) duyệt / từ chối yêu cầu\n"
        "  invite <nhóm> <user>         (Trưởng nhóm) mời người dùng vào nhóm\n"
        "  invites                      Xem lời mời gửi tới bạn\n"
        "  accept|decline <nhóm>        Đồng ý / từ chối lời mời\n"
        "  members [nhóm]               Liệt kê thành viên\n"
        "  leave <nhóm>                 Rời nhóm\n"
        "  kick <nhóm> <user>           (Trưởng nhóm) xóa thành viên\n"
        "Thư mục & file (trong nhóm đang chọn):\n"
        "  use <nhóm>                   Chọn nhóm làm việc\n"
        "  pwd | cd <thư_mục> | ls [thư_mục]\n"
        "  mkdir <thư_mục>              Tạo thư mục con\n"
        "  put <file_cục_bộ> [đích]     Upload (Ctrl+C để tạm dừng, chạy lại để tiếp tục)\n"
        "  get <file> [file_cục_bộ]     Download (Ctrl+C để tạm dừng, chạy lại để tiếp tục)\n"
        "  cp <nguồn> <đích>            Sao chép file/thư mục\n"
        "  mv <nguồn> <đích>            (Trưởng nhóm) di chuyển\n"
        "  rename <đường_dẫn> <tên_mới> (Trưởng nhóm) đổi tên\n"
        "  rm <đường_dẫn>               (Trưởng nhóm) xóa\n"
        "Khác:\n"
        "  ping | connect [host] [port] | help | quit\n");
}

static void cmd_login(int argc, char **argv)
{
    char pass[128];
    if (argc < 2) {
        printf("Cách dùng: login <user> [pass]\n");
        return;
    }
    if (argc >= 3) snprintf(pass, sizeof pass, "%s", argv[2]);
    else read_password("Mật khẩu: ", pass, sizeof pass);
    resp_t r;
    if (REQ(&r, "LOGIN", argv[1], pass) < 0) return;
    show(&r);
    if (r.code == ST_OK) {
        snprintf(g_user, sizeof g_user, "%s", argv[1]);
        g_group[0] = g_cwd[0] = '\0';
        if (r.nlines > 0) printf("  Mã phiên: %s\n", r.lines[0]);
    }
    resp_free(&r);
}

static void cmd_logout(void)
{
    if (SIMPLE("LOGOUT") == ST_OK) g_user[0] = g_group[0] = g_cwd[0] = '\0';
}

static void cmd_whoami(void)
{
    resp_t r;
    if (REQ(&r, "WHOAMI") < 0) return;
    if (r.code != ST_OK) show(&r);
    for (int i = 0; i < r.nlines; i++) {
        char *c[2];
        split_tab(r.lines[i], c, 2);
        printf("  %-16s %s\n", c[0], c[1]);
    }
    resp_free(&r);
}

static void cmd_passwd(int argc, char **argv)
{
    char oldp[128], newp[128];
    if (argc >= 3) {
        snprintf(oldp, sizeof oldp, "%s", argv[1]);
        snprintf(newp, sizeof newp, "%s", argv[2]);
    } else {
        read_password("Mật khẩu cũ: ", oldp, sizeof oldp);
        read_password("Mật khẩu mới: ", newp, sizeof newp);
    }
    SIMPLE("PASSWD", oldp, newp);
}

static void cmd_groups(void)
{
    resp_t r;
    char ts[32];
    if (REQ(&r, "GROUP_LIST") < 0) return;
    if (r.code != ST_OK) {
        show(&r);
        resp_free(&r);
        return;
    }
    if (r.nlines == 0) printf("  (chưa có nhóm nào)\n");
    else printf("  %-20s %-16s %6s  %-19s  %s\n", "NHOM", "TRUONG NHOM", "SO TV", "NGAY TAO", "VAI TRO CUA BAN");
    for (int i = 0; i < r.nlines; i++) {
        char *c[5];
        split_tab(r.lines[i], c, 5);
        printf("  %-20s %-16s %6s  %-19s  %s\n", c[0], c[1], c[2], epoch_str(c[4], ts, sizeof ts),
               role_vi(c[3]));
    }
    resp_free(&r);
}

static void cmd_members(int argc, char **argv)
{
    const char *g = argc > 1 ? argv[1] : g_group;
    resp_t r;
    char ts[32];
    if (!g[0]) {
        printf("Cách dùng: members <nhóm>\n");
        return;
    }
    if (REQ(&r, "MEMBER_LIST", g) < 0) return;
    show(&r);
    if (r.code == ST_OK) {
        printf("  %-20s %-12s %-19s  %s\n", "THANH VIEN", "VAI TRO", "THAM GIA LUC", "TRANG THAI");
        for (int i = 0; i < r.nlines; i++) {
            char *c[4];
            split_tab(r.lines[i], c, 4);
            printf("  %-20s %-12s %-19s  %s\n", c[0], !strcmp(c[1], "leader") ? "truong nhom" : "thanh vien",
                   epoch_str(c[2], ts, sizeof ts), atoi(c[3]) ? "online" : "offline");
        }
    }
    resp_free(&r);
}

static void cmd_requests(int argc, char **argv)
{
    const char *g = argc > 1 ? argv[1] : g_group;
    resp_t r;
    char ts[32];
    if (!g[0]) {
        printf("Cách dùng: requests <nhóm>\n");
        return;
    }
    if (REQ(&r, "REQUEST_LIST", g) < 0) return;
    show(&r);
    for (int i = 0; i < r.nlines && r.code == ST_OK; i++) {
        char *c[2];
        split_tab(r.lines[i], c, 2);
        printf("  - %-20s gửi lúc %s\n", c[0], epoch_str(c[1], ts, sizeof ts));
    }
    resp_free(&r);
}

static void cmd_invites(void)
{
    resp_t r;
    char ts[32];
    if (REQ(&r, "INVITE_LIST") < 0) return;
    show(&r);
    for (int i = 0; i < r.nlines && r.code == ST_OK; i++) {
        char *c[3];
        split_tab(r.lines[i], c, 3);
        printf("  - nhóm %-20s mời bởi %-16s lúc %s\n", c[0], c[1], epoch_str(c[2], ts, sizeof ts));
    }
    resp_free(&r);
}

static void cmd_use(int argc, char **argv)
{
    resp_t r;
    if (argc < 2) {
        printf("Cách dùng: use <nhóm>\n");
        return;
    }
    if (REQ(&r, "LIST", argv[1], "") < 0) return;
    if (r.code == ST_OK) {
        snprintf(g_group, sizeof g_group, "%s", argv[1]);
        g_cwd[0] = '\0';
        printf("[OK] Đang làm việc trong nhóm '%s' (%s)\n", g_group, r.msg);
    } else {
        show(&r);
    }
    resp_free(&r);
}

static void cmd_ls(int argc, char **argv)
{
    char path[FS_PATH_MAX + 1], ts[32], sz[32];
    resp_t r;
    if (need_group() < 0) return;
    if (resolve(argc > 1 ? argv[1] : ".", path, sizeof path) < 0) {
        printf("Đường dẫn quá dài\n");
        return;
    }
    if (REQ(&r, "LIST", g_group, path) < 0) return;
    if (r.code != ST_OK) {
        show(&r);
        resp_free(&r);
        return;
    }
    printf("  [%s] /%s  (%s)\n", g_group, path, r.msg);
    for (int i = 0; i < r.nlines; i++) {
        char *c[4];
        split_tab(r.lines[i], c, 4);
        int dir = c[0][0] == 'D';
        fmt_size(strtoull(c[1], NULL, 10), sz, sizeof sz);
        printf("  %s  %10s  %s  %s%s\n", dir ? "<DIR>" : "     ", dir ? "-" : sz,
               epoch_str(c[2], ts, sizeof ts), c[3], dir ? "/" : "");
    }
    resp_free(&r);
}

static void cmd_cd(int argc, char **argv)
{
    char path[FS_PATH_MAX + 1];
    resp_t r;
    if (need_group() < 0) return;
    if (resolve(argc > 1 ? argv[1] : "/", path, sizeof path) < 0) return;
    if (REQ(&r, "LIST", g_group, path) < 0) return;
    if (r.code == ST_OK) snprintf(g_cwd, sizeof g_cwd, "%s", path);
    else show(&r);
    resp_free(&r);
}

/* Lệnh có dạng: <LỆNH> nhóm đường_dẫn [tham_số] */
static void cmd_path_op(const char *op, int argc, char **argv, int need, const char *usage)
{
    char a[FS_PATH_MAX + 1], b[FS_PATH_MAX + 1];
    if (argc < need + 1) {
        printf("Cách dùng: %s\n", usage);
        return;
    }
    if (need_group() < 0) return;
    if (resolve(argv[1], a, sizeof a) < 0) return;
    if (!strcmp(op, "MKDIR") || !strcmp(op, "DELETE")) {
        if (!strcmp(op, "DELETE") && g_tty) {
            char ans[16];
            printf("Xóa vĩnh viễn '/%s'? (y/N): ", a);
            fflush(stdout);
            if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) {
                printf("Đã hủy.\n");
                return;
            }
        }
        SIMPLE(op, g_group, a);
    } else if (!strcmp(op, "RENAME")) {
        SIMPLE(op, g_group, a, argv[2]);                  /* tên mới, không phải đường dẫn */
    } else {
        if (resolve(argv[2], b, sizeof b) < 0) return;
        SIMPLE(op, g_group, a, b);
    }
}

static void cmd_put(int argc, char **argv)
{
    char remote[FS_PATH_MAX + 1], szs[32];
    resp_t r;
    if (argc < 2) {
        printf("Cách dùng: put <file_cục_bộ> [đường_dẫn_đích]\n");
        return;
    }
    if (need_group() < 0) return;
    const char *local = argv[1];
    const char *rin = argc > 2 ? argv[2] : path_base(local);
    if (resolve(rin, remote, sizeof remote) < 0) {
        printf("Đường dẫn đích không hợp lệ\n");
        return;
    }
    /* Đích là thư mục ("BaoCao/", "/", "." hoặc thư mục đã có) -> đặt file vào trong, giữ tên */
    if (argc > 2) {
        size_t rl = strlen(rin);
        int into_dir = !remote[0] || rin[rl - 1] == '/' || !strcmp(path_base(rin), ".") ||
                       !strcmp(path_base(rin), "..");
        if (!into_dir) {
            if (REQ(&r, "LIST", g_group, remote) < 0) return;
            into_dir = r.code == ST_OK;
            resp_free(&r);
        }
        if (into_dir) {
            const char *base = path_base(local);
            if (strlen(remote) + strlen(base) + 2 > sizeof remote) {
                printf("Đường dẫn đích quá dài\n");
                return;
            }
            if (remote[0]) strcat(remote, "/");
            strcat(remote, base);
        }
    }
    if (!remote[0]) {
        printf("Đường dẫn đích không hợp lệ\n");
        return;
    }
    int fd = open(local, O_RDONLY);
    if (fd < 0) {
        printf("Không mở được file cục bộ '%s': %s\n", local, strerror(errno));
        return;
    }
    struct stat st;
    fstat(fd, &st);
    if (!S_ISREG(st.st_mode)) {
        printf("'%s' không phải file thường\n", local);
        close(fd);
        return;
    }
    uint64_t size = (uint64_t)st.st_size;
    snprintf(szs, sizeof szs, "%llu", (unsigned long long)size);
    if (REQ(&r, "UPLOAD", g_group, remote, szs) < 0) {
        close(fd);
        return;
    }
    if (r.code != ST_READY) {
        show(&r);
        resp_free(&r);
        close(fd);
        return;
    }
    uint64_t offset = r.nlines > 0 ? strtoull(r.lines[0], NULL, 10) : 0;
    resp_free(&r);

    sha256_ctx h;
    sha256_init(&h);
    if (offset > 0) {
        char a[32];
        fmt_size(offset, a, sizeof a);
        printf("  Server đã có %s từ lần upload trước -> tiếp tục từ vị trí này\n", a);
        if (hash_local_prefix(fd, offset, &h) < 0) offset = 0;
    }
    lseek(fd, (off_t)offset, SEEK_SET);
    printf("  Upload '%s' -> [%s] /%s\n", local, g_group, remote);

    char *buf = malloc(FS_CHUNK);
    uint64_t sent = offset;
    double t0 = now_sec();
    int aborted = 0;
    g_intr = 0;
    while (sent < size) {
        if (g_intr) {
            aborted = 1;
            break;
        }
        size_t want = size - sent > FS_CHUNK ? FS_CHUNK : (size_t)(size - sent);
        ssize_t n = read(fd, buf, want);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            printf("\nLỗi đọc file cục bộ\n");
            aborted = 1;
            break;
        }
        if (send_frame(g_fd, FT_DATA, buf, (uint32_t)n) < 0) {
            free(buf);
            close(fd);
            printf("\n");
            conn_lost();
            return;
        }
        sha256_update(&h, buf, (size_t)n);
        sent += (uint64_t)n;
        progress(sent, size, sent - offset, t0, 0);
    }
    free(buf);
    close(fd);
    if (aborted) {
        send_frame(g_fd, FT_ABORT, "user", 4);
        printf("\n");
        if (read_resp(&r) == 0) {
            show(&r);
            printf("  Chạy lại lệnh put để tiếp tục từ chỗ đã dừng.\n");
            resp_free(&r);
        }
        return;
    }
    char hex[65];
    sha256_final_hex(&h, hex);
    send_frame(g_fd, FT_END, hex, 64);
    progress(sent, size, sent - offset, t0, 1);
    if (read_resp(&r) == 0) {
        show(&r);
        if (r.code == ST_OK) printf("  SHA-256: %s\n", hex);
        resp_free(&r);
    }
}

static void cmd_get(int argc, char **argv)
{
    char remote[FS_PATH_MAX + 1], part[PATH_MAX], offs[32], localbuf[PATH_MAX];
    struct stat st;
    resp_t r;
    if (argc < 2) {
        printf("Cách dùng: get <file_trên_server> [file_cục_bộ]\n");
        return;
    }
    if (need_group() < 0) return;
    if (resolve(argv[1], remote, sizeof remote) < 0 || !remote[0]) {
        printf("Đường dẫn không hợp lệ\n");
        return;
    }
    const char *local = argc > 2 ? argv[2] : path_base(remote);
    if (stat(local, &st) == 0 && S_ISDIR(st.st_mode)) {      /* đích cục bộ là thư mục */
        snprintf(localbuf, sizeof localbuf, "%s/%s", local, path_base(remote));
        local = localbuf;
    }
    if (stat(local, &st) == 0) {
        printf("File cục bộ '%s' đã tồn tại, hãy chỉ định tên khác.\n", local);
        return;
    }
    snprintf(part, sizeof part, "%s.part", local);
    uint64_t offset = 0;
    if (stat(part, &st) == 0 && S_ISREG(st.st_mode)) offset = (uint64_t)st.st_size;
    snprintf(offs, sizeof offs, "%llu", (unsigned long long)offset);

    if (REQ(&r, "DOWNLOAD", g_group, remote, offs) < 0) return;
    if (r.code != ST_READY) {
        show(&r);
        if (r.code == ST_BADREQ && offset > 0) {
            unlink(part);
            printf("  File tạm '%s' không còn hợp lệ, đã xóa. Hãy thử lại.\n", part);
        }
        resp_free(&r);
        return;
    }
    uint64_t size = r.nlines > 0 ? strtoull(r.lines[0], NULL, 10) : 0;
    resp_free(&r);

    int fd = open(part, O_RDWR | O_CREAT, 0644);
    if (fd < 0) {
        printf("Không tạo được file '%s': %s\n", part, strerror(errno));
        conn_lost();             /* server đang gửi dữ liệu, không thể đồng bộ lại */
        return;
    }
    sha256_ctx h;
    sha256_init(&h);
    if (offset > 0) {
        char a[32];
        fmt_size(offset, a, sizeof a);
        printf("  Đã có %s từ lần tải trước -> tiếp tục từ vị trí này\n", a);
        hash_local_prefix(fd, offset, &h);
    }
    lseek(fd, (off_t)offset, SEEK_SET);
    printf("  Download [%s] /%s -> '%s'\n", g_group, remote, local);

    uint64_t got = offset;
    double t0 = now_sec();
    int abort_sent = 0;
    g_intr = 0;
    for (;;) {
        frame_t fr;
        int rc = recv_frame(g_fd, &fr, FS_MAX_PAYLOAD);
        if (rc != FR_OK) {
            close(fd);
            printf("\n");
            conn_lost();
            printf("  Phần đã tải được giữ trong '%s'.\n", part);
            return;
        }
        if (fr.type == FT_DATA) {
            if (write_all_fd(fd, fr.data, fr.len) < 0) {
                printf("\nLỗi ghi file cục bộ: %s\n", strerror(errno));
                frame_free(&fr);
                close(fd);
                conn_lost();
                return;
            }
            sha256_update(&h, fr.data, fr.len);
            got += fr.len;
            frame_free(&fr);
            progress(got, size, got - offset, t0, 0);
            if (g_intr && !abort_sent) {          /* gửi ABORT ngược chiều khi đang nhận */
                send_frame(g_fd, FT_ABORT, "user", 4);
                abort_sent = 1;
            }
            continue;
        }
        if (fr.type == FT_END) {
            char hex[65];
            sha256_final_hex(&h, hex);
            int ok = fr.len == 64 && strncmp(fr.data, hex, 64) == 0;
            frame_free(&fr);
            close(fd);
            progress(got, size, got - offset, t0, 1);
            if (ok && got == size && rename(part, local) == 0) {
                printf("[OK] Download thành công, SHA-256 khớp: %s\n", hex);
            } else {
                unlink(part);
                printf("[LỖI] File tải về bị sai lệch (SHA-256/kích thước không khớp), đã hủy\n");
            }
            return;
        }
        if (fr.type == FT_ABORT) {
            frame_free(&fr);
            close(fd);
            char a[32];
            fmt_size(got, a, sizeof a);
            printf("\n[TẠM DỪNG] Đã tải %s, lưu trong '%s'. Chạy lại lệnh get để tiếp tục.\n", a, part);
            return;
        }
        frame_free(&fr);
        close(fd);
        printf("\n!! Sai giao thức khi đang tải file\n");
        conn_lost();
        return;
    }
}

static void cmd_ping(void)
{
    resp_t r;
    double t0 = now_sec();
    if (REQ(&r, "PING") < 0) return;
    printf("[OK] %s - thời gian khứ hồi (RTT) %.3f ms\n", r.msg, (now_sec() - t0) * 1000.0);
    resp_free(&r);
}

/* ======================================================================== */
/* Vòng lặp chính                                                            */
/* ======================================================================== */

static int need_args(int argc, int n, const char *usage)
{
    if (argc < n + 1) {
        printf("Cách dùng: %s\n", usage);
        return -1;
    }
    return 0;
}

static int execute(int argc, char **argv)
{
    const char *c = argv[0];
    if (!strcmp(c, "quit") || !strcmp(c, "exit")) return 1;
    else if (!strcmp(c, "help") || !strcmp(c, "?")) cmd_help();
    else if (!strcmp(c, "connect")) {
        if (argc > 1) snprintf(g_host, sizeof g_host, "%s", argv[1]);
        if (argc > 2) snprintf(g_port, sizeof g_port, "%s", argv[2]);
        do_connect();
    }
    else if (!strcmp(c, "ping")) cmd_ping();
    else if (!strcmp(c, "register")) { if (!need_args(argc, 2, "register <user> <pass>")) SIMPLE("REGISTER", argv[1], argv[2]); }
    else if (!strcmp(c, "login")) cmd_login(argc, argv);
    else if (!strcmp(c, "logout")) cmd_logout();
    else if (!strcmp(c, "whoami")) cmd_whoami();
    else if (!strcmp(c, "passwd")) cmd_passwd(argc, argv);
    else if (!strcmp(c, "groups")) cmd_groups();
    else if (!strcmp(c, "create")) { if (!need_args(argc, 1, "create <nhóm>")) SIMPLE("GROUP_CREATE", argv[1]); }
    else if (!strcmp(c, "join")) { if (!need_args(argc, 1, "join <nhóm>")) SIMPLE("JOIN_REQUEST", argv[1]); }
    else if (!strcmp(c, "requests")) cmd_requests(argc, argv);
    else if (!strcmp(c, "approve")) { if (!need_args(argc, 2, "approve <nhóm> <user>")) SIMPLE("REQUEST_APPROVE", argv[1], argv[2]); }
    else if (!strcmp(c, "reject")) { if (!need_args(argc, 2, "reject <nhóm> <user>")) SIMPLE("REQUEST_REJECT", argv[1], argv[2]); }
    else if (!strcmp(c, "invite")) { if (!need_args(argc, 2, "invite <nhóm> <user>")) SIMPLE("INVITE", argv[1], argv[2]); }
    else if (!strcmp(c, "invites")) cmd_invites();
    else if (!strcmp(c, "accept")) { if (!need_args(argc, 1, "accept <nhóm>")) SIMPLE("INVITE_ACCEPT", argv[1]); }
    else if (!strcmp(c, "decline")) { if (!need_args(argc, 1, "decline <nhóm>")) SIMPLE("INVITE_DECLINE", argv[1]); }
    else if (!strcmp(c, "members")) cmd_members(argc, argv);
    else if (!strcmp(c, "leave")) {
        if (!need_args(argc, 1, "leave <nhóm>") && SIMPLE("LEAVE", argv[1]) == ST_OK &&
            !strcmp(argv[1], g_group))
            g_group[0] = g_cwd[0] = '\0';
    }
    else if (!strcmp(c, "kick")) { if (!need_args(argc, 2, "kick <nhóm> <user>")) SIMPLE("KICK", argv[1], argv[2]); }
    else if (!strcmp(c, "use")) cmd_use(argc, argv);
    else if (!strcmp(c, "pwd")) printf("  [%s] /%s\n", g_group[0] ? g_group : "(chưa chọn nhóm)", g_cwd);
    else if (!strcmp(c, "cd")) cmd_cd(argc, argv);
    else if (!strcmp(c, "ls")) cmd_ls(argc, argv);
    else if (!strcmp(c, "mkdir")) cmd_path_op("MKDIR", argc, argv, 1, "mkdir <thư_mục>");
    else if (!strcmp(c, "rm")) cmd_path_op("DELETE", argc, argv, 1, "rm <đường_dẫn>");
    else if (!strcmp(c, "rename")) cmd_path_op("RENAME", argc, argv, 2, "rename <đường_dẫn> <tên_mới>");
    else if (!strcmp(c, "cp")) cmd_path_op("COPY", argc, argv, 2, "cp <nguồn> <đích>");
    else if (!strcmp(c, "mv")) cmd_path_op("MOVE", argc, argv, 2, "mv <nguồn> <đích>");
    else if (!strcmp(c, "put")) cmd_put(argc, argv);
    else if (!strcmp(c, "get")) cmd_get(argc, argv);
    else printf("Lệnh không hợp lệ: '%s' (gõ help để xem hướng dẫn)\n", c);
    return 0;
}

static void echo_command(int argc, char **argv)
{
    /* Chế độ chạy kịch bản (stdin không phải terminal): in lại lệnh, che mật khẩu */
    int secret = !strcmp(argv[0], "passwd") ? 1 : (!strcmp(argv[0], "login") || !strcmp(argv[0], "register")) ? 2 : 99;
    printf(">");
    for (int i = 0; i < argc; i++) printf(" %s", i >= secret ? "***" : argv[i]);
    printf("\n");
}

int main(int argc, char **argv)
{
    int opt;
    while ((opt = getopt(argc, argv, "h:p:")) != -1) {
        if (opt == 'h') snprintf(g_host, sizeof g_host, "%s", optarg);
        else if (opt == 'p') snprintf(g_port, sizeof g_port, "%s", optarg);
        else {
            fprintf(stderr, "Cách dùng: %s [-h host] [-p port]\n", argv[0]);
            return 1;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigint;              /* không SA_RESTART: fgets/recv bị ngắt */
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);

    g_tty = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("=== FileShare client (%s) - gõ 'help' để xem lệnh ===\n", FS_PROTO_NAME);
    do_connect();

    char line[4096], *av[16];
    for (;;) {
        if (g_tty) {
            printf("fs:%s%s%s:/%s> ", g_user[0] ? g_user : "(khách)", g_group[0] ? "@" : "",
                   g_group, g_cwd);
            fflush(stdout);
        }
        g_intr = 0;
        if (!fgets(line, sizeof line, stdin)) {
            if (ferror(stdin) && g_intr) {      /* Ctrl+C tại dấu nhắc: bỏ dòng hiện tại */
                clearerr(stdin);
                printf("\n");
                continue;
            }
            break;                              /* EOF (Ctrl+D) */
        }
        line[strcspn(line, "\r\n")] = '\0';
        int ac = tokenize(line, av, 16);
        if (ac == 0 || av[0][0] == '#') continue;
        if (!g_tty) echo_command(ac, av);
        if (execute(ac, av)) break;
    }
    if (g_fd >= 0) close(g_fd);
    printf("Tạm biệt!\n");
    return 0;
}
