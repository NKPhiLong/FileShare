/*
 * handlers.c - Vòng lặp phục vụ một client và xử lý từng lệnh của giao thức.
 */
#include "handlers.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "db.h"
#include "fsops.h"
#include "log.h"
#include "net.h"
#include "proto.h"
#include "sha256.h"

#define MAX_LOGIN_FAILS 5      /* sai mật khẩu 5 lần liên tiếp ...   */
#define LOCK_SECONDS    30     /* ... thì khóa tài khoản 30 giây     */
#define HASH_ROUNDS     5000   /* số vòng băm mật khẩu (key stretching) */

int        g_idle_timeout = 600;
atomic_int g_active_clients;

/* Khóa cho các thao tác cấu trúc trên hệ thống file (mkdir/rename/commit upload) */
static pthread_mutex_t g_fs = PTHREAD_MUTEX_INITIALIZER;

enum { ROLE_NONE = 0, ROLE_MEMBER = 1, ROLE_LEADER = 2 };

/* ======================================================================== */
/* Tiện ích                                                                  */
/* ======================================================================== */

static int reply(conn_t *c, int code, const char *msg, const char *body)
{
    c->last_code = code;
    snprintf(c->last_msg, sizeof c->last_msg, "%s", msg);
    send_response(c->fd, code, msg, body);
    return 0;
}

__attribute__((format(printf, 3, 4)))
static int replyf(conn_t *c, int code, const char *fmt, ...)
{
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    return reply(c, code, msg, NULL);
}

static int reply_body(conn_t *c, int code, const char *msg, sbuf_t *b)
{
    reply(c, code, msg, b->p);
    sb_free(b);
    return 0;
}

/* Băm mật khẩu: SHA-256 có salt ngẫu nhiên, lặp HASH_ROUNDS vòng */
static void hash_password(const char *salt, const char *pass, char out[65])
{
    uint8_t d[32];
    sha256_ctx h;
    sha256_init(&h);
    sha256_update(&h, salt, strlen(salt));
    sha256_update(&h, pass, strlen(pass));
    sha256_final(&h, d);
    for (int i = 1; i < HASH_ROUNDS; i++) {
        sha256_init(&h);
        sha256_update(&h, d, sizeof d);
        sha256_update(&h, salt, strlen(salt));
        sha256_update(&h, pass, strlen(pass));
        sha256_final(&h, d);
    }
    hex_encode(d, sizeof d, out);
}

/* So sánh thời gian hằng: tránh tấn công đo thời gian (timing attack) */
static int const_eq(const char *a, const char *b, size_t n)
{
    unsigned char r = 0;
    for (size_t i = 0; i < n; i++) r |= (unsigned char)(a[i] ^ b[i]);
    return r == 0;
}

static int role_of(const group_t *g, const char *user)
{
    if (strcmp(g->leader, user) == 0) return ROLE_LEADER;
    return db_member_find(g->id, user) ? ROLE_MEMBER : ROLE_NONE;
}

static const char *role_name(int r)
{
    return r == ROLE_LEADER ? "leader" : r == ROLE_MEMBER ? "member" : "none";
}

/* KIỂM SOÁT QUYỀN TRUY CẬP: gọi khi đang giữ g_db.
 * Trả 0 nếu người dùng có vai trò >= min_role trong nhóm, ngược lại điền mã lỗi. */
static int check_group_locked(const char *gname, const char *user, int min_role,
                              group_t **out, int *code, const char **msg)
{
    group_t *g = db_group_find(gname);
    if (!g) {
        *code = ST_NOTFOUND;
        *msg = "Nhóm không tồn tại";
        return -1;
    }
    int r = role_of(g, user);
    if (r == ROLE_NONE) {
        *code = ST_FORBIDDEN;
        *msg = "Bạn không phải thành viên của nhóm này";
        return -1;
    }
    if (r < min_role) {
        *code = ST_FORBIDDEN;
        *msg = "Chỉ trưởng nhóm mới có quyền thực hiện thao tác này";
        return -1;
    }
    *out = g;
    return 0;
}

/* Kiểm tra quyền và lấy id nhóm (tự khóa/mở khóa g_db) */
static int need_group(conn_t *c, const char *gname, int min_role, int *gid)
{
    int code;
    const char *msg;
    group_t *g;
    pthread_mutex_lock(&g_db);
    int rc = check_group_locked(gname, c->user, min_role, &g, &code, &msg);
    if (rc == 0) *gid = g->id;
    pthread_mutex_unlock(&g_db);
    if (rc < 0) reply(c, code, msg, NULL);
    return rc;
}

static void group_path(int gid, const char *rel, char *out, size_t n)
{
    if (rel[0]) snprintf(out, n, "%s/groups/%d/%s", db_dir(), gid, rel);
    else snprintf(out, n, "%s/groups/%d", db_dir(), gid);
}

/* Chuẩn hoá + kiểm tra đường dẫn do client gửi lên (chống path traversal) */
static int need_path(conn_t *c, const char *in, char *rel, int allow_root)
{
    if (normalize_path(in, rel, FS_PATH_MAX + 1) < 0) {
        reply(c, ST_BADREQ, "Đường dẫn không hợp lệ (không dùng '..', tên ẩn hoặc ký tự điều khiển)", NULL);
        return -1;
    }
    if (!allow_root && !rel[0]) {
        reply(c, ST_BADREQ, "Không thể thao tác trên thư mục gốc của nhóm", NULL);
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

/* Băm phần đầu [0, len) của file: dùng khi tiếp tục truyền (resume) */
static int hash_prefix(int fd, uint64_t len, sha256_ctx *h)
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

static void set_speed(conn_t *c, uint64_t bytes, double secs)
{
    char sz[32];
    fmt_size(bytes, sz, sizeof sz);
    if (secs < 1e-6) secs = 1e-6;
    snprintf(c->extra, sizeof c->extra, "%s trong %.2fs, %.1f MB/s",
             sz, secs, (double)bytes / secs / 1048576.0);
}

/* ======================================================================== */
/* Tài khoản & phiên                                                         */
/* ======================================================================== */

static int h_ping(conn_t *c, char **f)
{
    (void)f;
    return reply(c, ST_OK, "PONG", NULL);
}

static int h_register(conn_t *c, char **f)
{
    const char *user = f[1], *pass = f[2];
    if (!valid_username(user))
        return reply(c, ST_BADREQ, "Tên tài khoản phải dài 3-32 ký tự, chỉ gồm chữ, số và '_'", NULL);
    if (!valid_password(pass))
        return reply(c, ST_BADREQ, "Mật khẩu phải dài 4-64 ký tự", NULL);

    uint8_t rnd[16];
    char salt[33], hash[65];
    if (random_bytes(rnd, sizeof rnd) < 0) return reply(c, ST_SERVERERR, "Không tạo được salt", NULL);
    hex_encode(rnd, sizeof rnd, salt);
    hash_password(salt, pass, hash);          /* tính toán nặng: làm ngoài vùng khóa */

    pthread_mutex_lock(&g_db);
    if (db_user_find(user)) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_CONFLICT, "Tên tài khoản đã tồn tại", NULL);
    }
    db_user_add(user, salt, hash);
    int rc = db_save_users();
    pthread_mutex_unlock(&g_db);
    if (rc < 0) return reply(c, ST_SERVERERR, "Lỗi lưu dữ liệu tài khoản", NULL);
    return reply(c, ST_OK, "Đăng ký tài khoản thành công", NULL);
}

static int h_login(conn_t *c, char **f)
{
    char salt[33], hash[65], calc[65];
    time_t now = time(NULL);

    if (c->authed) return reply(c, ST_CONFLICT, "Kết nối này đã đăng nhập, hãy LOGOUT trước", NULL);

    pthread_mutex_lock(&g_db);
    user_t *u = db_user_find(f[1]);
    if (!u) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_UNAUTH, "Sai tên đăng nhập hoặc mật khẩu", NULL);
    }
    if (u->locked_until > now) {
        long left = (long)(u->locked_until - now);
        pthread_mutex_unlock(&g_db);
        return replyf(c, ST_LOCKED, "Tài khoản bị tạm khóa %ld giây do nhập sai mật khẩu %d lần",
                      left, MAX_LOGIN_FAILS);
    }
    snprintf(salt, sizeof salt, "%s", u->salt);
    snprintf(hash, sizeof hash, "%s", u->hash);
    pthread_mutex_unlock(&g_db);

    hash_password(salt, f[2], calc);
    int ok = const_eq(calc, hash, 64);

    pthread_mutex_lock(&g_db);
    u = db_user_find(f[1]);                   /* tìm lại: mảng có thể đã realloc */
    if (!u) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_UNAUTH, "Sai tên đăng nhập hoặc mật khẩu", NULL);
    }
    if (!ok) {
        if (++u->fails >= MAX_LOGIN_FAILS) {
            u->fails = 0;
            u->locked_until = now + LOCK_SECONDS;
        }
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_UNAUTH, "Sai tên đăng nhập hoặc mật khẩu", NULL);
    }
    u->fails = 0;
    if (db_session_find(u->name)) {           /* mỗi tài khoản chỉ một phiên */
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_CONFLICT, "Tài khoản đang đăng nhập ở một phiên khác", NULL);
    }
    session_t *s = db_session_add(u->name, c->addr);
    snprintf(c->sid, sizeof c->sid, "%s", s->sid);
    snprintf(c->user, sizeof c->user, "%s", u->name);
    c->login_time = s->login_time;
    c->authed = 1;
    pthread_mutex_unlock(&g_db);
    return reply(c, ST_OK, "Đăng nhập thành công", c->sid);
}

static int h_logout(conn_t *c, char **f)
{
    (void)f;
    pthread_mutex_lock(&g_db);
    db_session_remove(c->sid);
    pthread_mutex_unlock(&g_db);
    c->authed = 0;
    c->sid[0] = '\0';
    return reply(c, ST_OK, "Đã đăng xuất", NULL);
}

static int h_whoami(conn_t *c, char **f)
{
    (void)f;
    char ts[32];
    sbuf_t b;
    sb_init(&b);
    fmt_time(c->login_time, ts, sizeof ts);
    sb_printf(&b, "user\t%s\nsession\t%s\naddress\t%s\nlogin_time\t%s\nonline_seconds\t%ld",
              c->user, c->sid, c->addr, ts, (long)(time(NULL) - c->login_time));
    return reply_body(c, ST_OK, "Thông tin phiên", &b);
}

static int h_passwd(conn_t *c, char **f)
{
    char salt[33], hash[65], calc[65];
    if (!valid_password(f[2])) return reply(c, ST_BADREQ, "Mật khẩu mới phải dài 4-64 ký tự", NULL);

    pthread_mutex_lock(&g_db);
    user_t *u = db_user_find(c->user);
    if (!u) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_NOTFOUND, "Tài khoản không tồn tại", NULL);
    }
    snprintf(salt, sizeof salt, "%s", u->salt);
    snprintf(hash, sizeof hash, "%s", u->hash);
    pthread_mutex_unlock(&g_db);

    hash_password(salt, f[1], calc);
    if (!const_eq(calc, hash, 64)) return reply(c, ST_UNAUTH, "Mật khẩu cũ không đúng", NULL);

    uint8_t rnd[16];
    random_bytes(rnd, sizeof rnd);
    hex_encode(rnd, sizeof rnd, salt);
    hash_password(salt, f[2], calc);

    pthread_mutex_lock(&g_db);
    u = db_user_find(c->user);
    if (u) {
        snprintf(u->salt, sizeof u->salt, "%s", salt);
        snprintf(u->hash, sizeof u->hash, "%s", calc);
        db_save_users();
    }
    pthread_mutex_unlock(&g_db);
    return reply(c, ST_OK, "Đổi mật khẩu thành công", NULL);
}

/* ======================================================================== */
/* Nhóm                                                                      */
/* ======================================================================== */

static int h_group_create(conn_t *c, char **f)
{
    if (!valid_groupname(f[1]))
        return reply(c, ST_BADREQ, "Tên nhóm dài 1-32 ký tự, gồm chữ, số, '_', '-', '.'", NULL);

    char path[PATH_MAX];
    pthread_mutex_lock(&g_db);
    if (db_group_find(f[1])) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_CONFLICT, "Tên nhóm đã tồn tại", NULL);
    }
    group_t *g = db_group_add(f[1], c->user);
    int gid = g->id;
    db_member_add(gid, c->user);
    group_path(gid, "", path, sizeof path);
    if (mkdir(path, 0755) < 0 && errno != EEXIST) {      /* thư mục riêng của nhóm */
        db_member_remove(gid, c->user);
        g_ngroups--;
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_SERVERERR, "Không tạo được thư mục của nhóm", NULL);
    }
    db_save_groups();
    db_save_members();
    pthread_mutex_unlock(&g_db);
    return replyf(c, ST_OK, "Đã tạo nhóm '%s', bạn là trưởng nhóm", f[1]);
}

/* Mỗi dòng: TÊN \t TRƯỞNG_NHÓM \t SỐ_TV \t VAI_TRÒ_CỦA_TÔI \t NGÀY_TẠO */
static int h_group_list(conn_t *c, char **f)
{
    (void)f;
    sbuf_t b;
    sb_init(&b);
    pthread_mutex_lock(&g_db);
    int n = g_ngroups;
    for (int i = 0; i < g_ngroups; i++) {
        group_t *g = &g_groups[i];
        const char *my = role_name(role_of(g, c->user));
        if (!strcmp(my, "none")) {
            if (db_pending_find(g->id, c->user, PEND_REQUEST)) my = "requested";
            else if (db_pending_find(g->id, c->user, PEND_INVITE)) my = "invited";
        }
        if (i) sb_putn(&b, "\n", 1);
        sb_printf(&b, "%s\t%s\t%d\t%s\t%lld", g->name, g->leader,
                  db_member_count(g->id), my, (long long)g->created);
    }
    pthread_mutex_unlock(&g_db);
    char msg[64];
    snprintf(msg, sizeof msg, "%d nhóm", n);
    return reply_body(c, ST_OK, msg, &b);
}

typedef struct {
    member_t m;
    int leader;
    int online;
} mrow_t;

static int cmp_mrow(const void *a, const void *b)
{
    const mrow_t *x = a, *y = b;
    if (x->leader != y->leader) return y->leader - x->leader;
    if (x->m.joined != y->m.joined) return x->m.joined < y->m.joined ? -1 : 1;
    return strcmp(x->m.user, y->m.user);
}

/* Mỗi dòng: TÀI_KHOẢN \t VAI_TRÒ \t THỜI_GIAN_THAM_GIA \t ONLINE(0/1) */
static int h_member_list(conn_t *c, char **f)
{
    int code;
    const char *msg;
    group_t *g;
    pthread_mutex_lock(&g_db);
    if (check_group_locked(f[1], c->user, ROLE_MEMBER, &g, &code, &msg) < 0) {
        pthread_mutex_unlock(&g_db);
        return reply(c, code, msg, NULL);
    }
    mrow_t *rows = malloc(sizeof(mrow_t) * (size_t)(g_nmembers + 1));
    int n = 0;
    for (int i = 0; i < g_nmembers; i++) {
        if (g_members[i].gid != g->id) continue;
        rows[n].m = g_members[i];
        rows[n].leader = strcmp(g->leader, g_members[i].user) == 0;
        rows[n].online = db_session_find(g_members[i].user) != NULL;
        n++;
    }
    pthread_mutex_unlock(&g_db);

    qsort(rows, (size_t)n, sizeof(mrow_t), cmp_mrow);
    sbuf_t b;
    sb_init(&b);
    for (int i = 0; i < n; i++) {
        if (i) sb_putn(&b, "\n", 1);
        sb_printf(&b, "%s\t%s\t%lld\t%d", rows[i].m.user, rows[i].leader ? "leader" : "member",
                  (long long)rows[i].m.joined, rows[i].online);
    }
    free(rows);
    char m2[64];
    snprintf(m2, sizeof m2, "%d thành viên", n);
    return reply_body(c, ST_OK, m2, &b);
}

static int h_join_request(conn_t *c, char **f)
{
    pthread_mutex_lock(&g_db);
    group_t *g = db_group_find(f[1]);
    int code = ST_OK;
    const char *msg = "Đã gửi yêu cầu tham gia, chờ trưởng nhóm phê duyệt";
    if (!g) {
        code = ST_NOTFOUND;
        msg = "Nhóm không tồn tại";
    } else if (role_of(g, c->user) != ROLE_NONE) {
        code = ST_CONFLICT;
        msg = "Bạn đã là thành viên của nhóm";
    } else if (db_pending_find(g->id, c->user, PEND_REQUEST)) {
        code = ST_CONFLICT;
        msg = "Bạn đã gửi yêu cầu rồi, đang chờ trưởng nhóm phê duyệt";
    } else if (db_pending_find(g->id, c->user, PEND_INVITE)) {
        code = ST_CONFLICT;
        msg = "Bạn đang có lời mời vào nhóm này, hãy chấp nhận lời mời";
    } else {
        db_pending_add(g->id, c->user, PEND_REQUEST, c->user);
        db_save_pending();
    }
    pthread_mutex_unlock(&g_db);
    return reply(c, code, msg, NULL);
}

/* Trưởng nhóm xem các yêu cầu đang chờ. Mỗi dòng: TÀI_KHOẢN \t THỜI_GIAN */
static int h_request_list(conn_t *c, char **f)
{
    int code, n = 0;
    const char *msg;
    group_t *g;
    sbuf_t b;
    sb_init(&b);
    pthread_mutex_lock(&g_db);
    if (check_group_locked(f[1], c->user, ROLE_LEADER, &g, &code, &msg) < 0) {
        pthread_mutex_unlock(&g_db);
        return reply(c, code, msg, NULL);
    }
    for (int i = 0; i < g_npending; i++) {
        pending_t *p = &g_pending[i];
        if (p->gid != g->id || p->type != PEND_REQUEST) continue;
        if (n++) sb_putn(&b, "\n", 1);
        sb_printf(&b, "%s\t%lld", p->user, (long long)p->time);
    }
    pthread_mutex_unlock(&g_db);
    char m2[64];
    snprintf(m2, sizeof m2, "%d yêu cầu đang chờ", n);
    return reply_body(c, ST_OK, m2, &b);
}

static int request_decide(conn_t *c, char **f, int approve)
{
    int code;
    const char *msg;
    group_t *g;
    pthread_mutex_lock(&g_db);
    if (check_group_locked(f[1], c->user, ROLE_LEADER, &g, &code, &msg) < 0) {
        pthread_mutex_unlock(&g_db);
        return reply(c, code, msg, NULL);
    }
    if (!db_pending_find(g->id, f[2], PEND_REQUEST)) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_NOTFOUND, "Không có yêu cầu tham gia nào của người dùng này", NULL);
    }
    db_pending_remove(g->id, f[2], PEND_REQUEST);
    if (approve) {
        db_member_add(g->id, f[2]);
        db_save_members();
    }
    db_save_pending();
    pthread_mutex_unlock(&g_db);
    return approve ? replyf(c, ST_OK, "Đã chấp nhận '%s' vào nhóm", f[2])
                   : replyf(c, ST_OK, "Đã từ chối yêu cầu của '%s'", f[2]);
}

static int h_request_approve(conn_t *c, char **f) { return request_decide(c, f, 1); }
static int h_request_reject(conn_t *c, char **f)  { return request_decide(c, f, 0); }

static int h_invite(conn_t *c, char **f)
{
    int code = ST_OK;
    const char *msg = NULL;
    group_t *g;
    pthread_mutex_lock(&g_db);
    if (check_group_locked(f[1], c->user, ROLE_LEADER, &g, &code, &msg) == 0) {
        if (!db_user_find(f[2])) {
            code = ST_NOTFOUND;
            msg = "Người dùng không tồn tại";
        } else if (role_of(g, f[2]) != ROLE_NONE) {
            code = ST_CONFLICT;
            msg = "Người này đã là thành viên của nhóm";
        } else if (db_pending_find(g->id, f[2], PEND_INVITE)) {
            code = ST_CONFLICT;
            msg = "Đã mời người này, đang chờ phản hồi";
        } else if (db_pending_find(g->id, f[2], PEND_REQUEST)) {
            code = ST_CONFLICT;
            msg = "Người này đang xin vào nhóm, hãy phê duyệt yêu cầu của họ";
        } else {
            db_pending_add(g->id, f[2], PEND_INVITE, c->user);
            db_save_pending();
            msg = "Đã gửi lời mời, chờ người được mời đồng ý";
        }
    }
    pthread_mutex_unlock(&g_db);
    return reply(c, code, msg, NULL);
}

/* Lời mời gửi tới tôi. Mỗi dòng: NHÓM \t NGƯỜI_MỜI \t THỜI_GIAN */
static int h_invite_list(conn_t *c, char **f)
{
    (void)f;
    int n = 0;
    sbuf_t b;
    sb_init(&b);
    pthread_mutex_lock(&g_db);
    for (int i = 0; i < g_npending; i++) {
        pending_t *p = &g_pending[i];
        if (p->type != PEND_INVITE || strcmp(p->user, c->user) != 0) continue;
        group_t *g = db_group_by_id(p->gid);
        if (!g) continue;
        if (n++) sb_putn(&b, "\n", 1);
        sb_printf(&b, "%s\t%s\t%lld", g->name, p->by, (long long)p->time);
    }
    pthread_mutex_unlock(&g_db);
    char m2[64];
    snprintf(m2, sizeof m2, "%d lời mời", n);
    return reply_body(c, ST_OK, m2, &b);
}

static int invite_decide(conn_t *c, char **f, int accept)
{
    pthread_mutex_lock(&g_db);
    group_t *g = db_group_find(f[1]);
    if (!g) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_NOTFOUND, "Nhóm không tồn tại", NULL);
    }
    if (!db_pending_find(g->id, c->user, PEND_INVITE)) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_NOTFOUND, "Bạn không có lời mời vào nhóm này", NULL);
    }
    db_pending_remove(g->id, c->user, PEND_INVITE);
    if (accept) {
        db_pending_remove(g->id, c->user, PEND_REQUEST);
        db_member_add(g->id, c->user);
        db_save_members();
    }
    db_save_pending();
    pthread_mutex_unlock(&g_db);
    return accept ? replyf(c, ST_OK, "Đã tham gia nhóm '%s'", f[1])
                  : replyf(c, ST_OK, "Đã từ chối lời mời vào nhóm '%s'", f[1]);
}

static int h_invite_accept(conn_t *c, char **f)  { return invite_decide(c, f, 1); }
static int h_invite_decline(conn_t *c, char **f) { return invite_decide(c, f, 0); }

static int h_leave(conn_t *c, char **f)
{
    int code;
    const char *msg;
    group_t *g;
    char newleader[FS_NAME_MAX + 1] = "";
    pthread_mutex_lock(&g_db);
    if (check_group_locked(f[1], c->user, ROLE_MEMBER, &g, &code, &msg) < 0) {
        pthread_mutex_unlock(&g_db);
        return reply(c, code, msg, NULL);
    }
    if (role_of(g, c->user) == ROLE_LEADER) {
        /* Trưởng nhóm rời đi: chuyển quyền cho thành viên tham gia sớm nhất */
        member_t *best = NULL;
        for (int i = 0; i < g_nmembers; i++) {
            member_t *m = &g_members[i];
            if (m->gid != g->id || strcmp(m->user, c->user) == 0) continue;
            if (!best || m->joined < best->joined) best = m;
        }
        if (!best) {
            pthread_mutex_unlock(&g_db);
            return reply(c, ST_CONFLICT,
                         "Bạn là thành viên duy nhất của nhóm nên không thể rời nhóm", NULL);
        }
        snprintf(newleader, sizeof newleader, "%s", best->user);
        snprintf(g->leader, sizeof g->leader, "%s", newleader);
        db_save_groups();
    }
    db_member_remove(g->id, c->user);
    db_save_members();
    pthread_mutex_unlock(&g_db);
    if (newleader[0])
        return replyf(c, ST_OK, "Đã rời nhóm, quyền trưởng nhóm được chuyển cho '%s'", newleader);
    return replyf(c, ST_OK, "Đã rời nhóm '%s'", f[1]);
}

static int h_kick(conn_t *c, char **f)
{
    int code;
    const char *msg;
    group_t *g;
    pthread_mutex_lock(&g_db);
    if (check_group_locked(f[1], c->user, ROLE_LEADER, &g, &code, &msg) < 0) {
        pthread_mutex_unlock(&g_db);
        return reply(c, code, msg, NULL);
    }
    if (strcmp(f[2], c->user) == 0) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_BADREQ, "Không thể tự xóa chính mình, hãy dùng lệnh rời nhóm", NULL);
    }
    if (!db_member_find(g->id, f[2])) {
        pthread_mutex_unlock(&g_db);
        return reply(c, ST_NOTFOUND, "Người dùng này không phải thành viên của nhóm", NULL);
    }
    db_member_remove(g->id, f[2]);
    db_save_members();
    pthread_mutex_unlock(&g_db);
    return replyf(c, ST_OK, "Đã xóa '%s' khỏi nhóm", f[2]);
}

/* ======================================================================== */
/* Thư mục & file                                                            */
/* ======================================================================== */

static int h_list(conn_t *c, char **f)
{
    int gid, n = 0;
    char rel[FS_PATH_MAX + 1], full[PATH_MAX];
    struct stat st;
    if (need_group(c, f[1], ROLE_MEMBER, &gid) < 0) return 0;
    if (need_path(c, f[2], rel, 1) < 0) return 0;
    group_path(gid, rel, full, sizeof full);
    if (lstat(full, &st) < 0) return reply(c, ST_NOTFOUND, "Thư mục không tồn tại", NULL);
    if (!S_ISDIR(st.st_mode)) return reply(c, ST_BADREQ, "Đây là file, không phải thư mục", NULL);
    sbuf_t b;
    sb_init(&b);
    if (fs_list(full, &b, &n) < 0) {
        sb_free(&b);
        return reply(c, ST_SERVERERR, "Không đọc được thư mục", NULL);
    }
    char msg[64];
    snprintf(msg, sizeof msg, "%d mục", n);
    return reply_body(c, ST_OK, msg, &b);
}

static int check_parent_dir(conn_t *c, int gid, const char *rel)
{
    char parent[FS_PATH_MAX + 1], pfull[PATH_MAX];
    path_parent(rel, parent, sizeof parent);
    group_path(gid, parent, pfull, sizeof pfull);
    if (!fs_is_dir(pfull)) {
        reply(c, ST_NOTFOUND, "Thư mục cha/thư mục đích không tồn tại", NULL);
        return -1;
    }
    return 0;
}

static int h_mkdir(conn_t *c, char **f)
{
    int gid;
    char rel[FS_PATH_MAX + 1], full[PATH_MAX];
    if (need_group(c, f[1], ROLE_MEMBER, &gid) < 0) return 0;      /* thành viên bất kỳ */
    if (need_path(c, f[2], rel, 0) < 0) return 0;
    if (check_parent_dir(c, gid, rel) < 0) return 0;
    group_path(gid, rel, full, sizeof full);
    pthread_mutex_lock(&g_fs);
    int r = mkdir(full, 0755), e = errno;
    pthread_mutex_unlock(&g_fs);
    if (r < 0 && e == EEXIST) return reply(c, ST_CONFLICT, "Đã tồn tại file/thư mục cùng tên", NULL);
    if (r < 0) return reply(c, ST_SERVERERR, "Không tạo được thư mục", NULL);
    return replyf(c, ST_OK, "Đã tạo thư mục '/%s'", rel);
}

static int h_rename(conn_t *c, char **f)
{
    int gid;
    char rel[FS_PATH_MAX + 1], full[PATH_MAX], parent[FS_PATH_MAX + 1];
    char nrel[FS_PATH_MAX + 1], nfull[PATH_MAX];
    if (need_group(c, f[1], ROLE_LEADER, &gid) < 0) return 0;      /* chỉ trưởng nhóm */
    if (need_path(c, f[2], rel, 0) < 0) return 0;
    if (!valid_component(f[3])) return reply(c, ST_BADREQ, "Tên mới không hợp lệ", NULL);
    group_path(gid, rel, full, sizeof full);
    if (!fs_exists(full)) return reply(c, ST_NOTFOUND, "File/thư mục không tồn tại", NULL);
    int isdir = fs_is_dir(full);
    path_parent(rel, parent, sizeof parent);
    if (strlen(parent) + strlen(f[3]) + 2 > sizeof nrel) return reply(c, ST_BADREQ, "Đường dẫn quá dài", NULL);
    snprintf(nrel, sizeof nrel, "%s%s%s", parent, parent[0] ? "/" : "", f[3]);
    group_path(gid, nrel, nfull, sizeof nfull);

    pthread_mutex_lock(&g_fs);
    int exists = fs_exists(nfull);
    int r = exists ? -1 : rename(full, nfull);
    pthread_mutex_unlock(&g_fs);
    if (exists) return reply(c, ST_CONFLICT, "Đã tồn tại file/thư mục với tên mới", NULL);
    if (r < 0) return reply(c, ST_SERVERERR, "Đổi tên thất bại", NULL);
    return replyf(c, ST_OK, "Đã đổi tên %s '/%s' thành '%s'", isdir ? "thư mục" : "file", rel, f[3]);
}

static int h_delete(conn_t *c, char **f)
{
    int gid;
    char rel[FS_PATH_MAX + 1], full[PATH_MAX];
    if (need_group(c, f[1], ROLE_LEADER, &gid) < 0) return 0;      /* chỉ trưởng nhóm */
    if (need_path(c, f[2], rel, 0) < 0) return 0;
    group_path(gid, rel, full, sizeof full);
    if (!fs_exists(full)) return reply(c, ST_NOTFOUND, "File/thư mục không tồn tại", NULL);
    int isdir = fs_is_dir(full);
    if (fs_rm_rf(full) < 0) return reply(c, ST_SERVERERR, "Xóa thất bại", NULL);
    return replyf(c, ST_OK, "Đã xóa %s '/%s'", isdir ? "thư mục" : "file", rel);
}

/* Xác định đích cho COPY/MOVE: nếu đích là thư mục đã có (hoặc gốc) thì đặt vào trong
 * với cùng tên nguồn (giống lệnh cp/mv). Kiểm tra trùng, vòng lặp, thư mục cha. */
static int resolve_dst(conn_t *c, int gid, const char *src_rel, const char *dst_in,
                       char *dst_rel, char *dst_full)
{
    if (need_path(c, dst_in, dst_rel, 1) < 0) return -1;
    group_path(gid, dst_rel, dst_full, PATH_MAX);
    if (!dst_rel[0] || fs_is_dir(dst_full)) {
        char tmp[FS_PATH_MAX + 1];
        const char *base = path_base(src_rel);
        if (strlen(dst_rel) + strlen(base) + 2 > sizeof tmp) {
            reply(c, ST_BADREQ, "Đường dẫn quá dài", NULL);
            return -1;
        }
        snprintf(tmp, sizeof tmp, "%s%s%s", dst_rel, dst_rel[0] ? "/" : "", base);
        memcpy(dst_rel, tmp, strlen(tmp) + 1);
        group_path(gid, dst_rel, dst_full, PATH_MAX);
    }
    size_t n = strlen(src_rel);
    if (strcmp(dst_rel, src_rel) == 0 || (strncmp(dst_rel, src_rel, n) == 0 && dst_rel[n] == '/')) {
        reply(c, ST_BADREQ, "Đích không được trùng hoặc nằm bên trong nguồn", NULL);
        return -1;
    }
    if (fs_exists(dst_full)) {
        reply(c, ST_CONFLICT, "Đích đã tồn tại", NULL);
        return -1;
    }
    return check_parent_dir(c, gid, dst_rel);
}

static int copy_or_move(conn_t *c, char **f, int move)
{
    int gid;
    char srel[FS_PATH_MAX + 1], sfull[PATH_MAX], drel[FS_PATH_MAX + 1], dfull[PATH_MAX];
    /* COPY không làm mất dữ liệu -> thành viên được phép; MOVE làm mất bản gốc -> trưởng nhóm */
    if (need_group(c, f[1], move ? ROLE_LEADER : ROLE_MEMBER, &gid) < 0) return 0;
    if (need_path(c, f[2], srel, 0) < 0) return 0;
    group_path(gid, srel, sfull, sizeof sfull);
    if (!fs_exists(sfull)) return reply(c, ST_NOTFOUND, "Nguồn không tồn tại", NULL);
    int isdir = fs_is_dir(sfull);
    if (resolve_dst(c, gid, srel, f[3], drel, dfull) < 0) return 0;

    int r;
    if (move) {
        pthread_mutex_lock(&g_fs);
        r = fs_exists(dfull) ? -2 : rename(sfull, dfull);
        pthread_mutex_unlock(&g_fs);
    } else {
        r = fs_copy_rec(sfull, dfull);
        if (r < 0 && errno != EEXIST) fs_rm_rf(dfull);       /* dọn bản sao dở dang */
        if (r < 0 && errno == EEXIST) r = -2;
    }
    if (r == -2) return reply(c, ST_CONFLICT, "Đích đã tồn tại", NULL);
    if (r < 0) return reply(c, ST_SERVERERR, move ? "Di chuyển thất bại" : "Sao chép thất bại", NULL);
    return replyf(c, ST_OK, "Đã %s %s '/%s' -> '/%s'", move ? "di chuyển" : "sao chép",
                  isdir ? "thư mục" : "file", srel, drel);
}

static int h_copy(conn_t *c, char **f) { return copy_or_move(c, f, 0); }
static int h_move(conn_t *c, char **f) { return copy_or_move(c, f, 1); }

/* ------------------------------------------------------------------------ */
/* UPLOAD: client -> server                                                  */
/*                                                                           */
/*  C: REQ  UPLOAD\nnhóm\nđường_dẫn\nkích_thước                              */
/*  S: RES  150\nREADY\noffset        (offset > 0 nếu tiếp tục upload dở)     */
/*  C: DATA ... DATA (mỗi khối <= 64 KiB)                                     */
/*  C: END  sha256_hex(toàn bộ file)                                          */
/*  S: RES  200 / 4xx                                                         */
/* ------------------------------------------------------------------------ */

static void part_path(int gid, const char *user, const char *rel, char *out, size_t n)
{
    char key[65], buf[FS_PATH_MAX + 64];
    snprintf(buf, sizeof buf, "%d|%s|%s", gid, user, rel);
    sha256_hex(buf, strlen(buf), key);
    snprintf(out, n, "%s/parts/%.32s.part", db_dir(), key);
}

static int h_upload(conn_t *c, char **f)
{
    int gid;
    uint64_t size;
    char rel[FS_PATH_MAX + 1], full[PATH_MAX], part[PATH_MAX];

    if (need_group(c, f[1], ROLE_MEMBER, &gid) < 0) return 0;      /* thành viên bất kỳ */
    if (need_path(c, f[2], rel, 0) < 0) return 0;
    if (parse_u64(f[3], &size) < 0) return reply(c, ST_BADREQ, "Kích thước file không hợp lệ", NULL);
    if (check_parent_dir(c, gid, rel) < 0) return 0;
    group_path(gid, rel, full, sizeof full);
    if (fs_exists(full))
        return reply(c, ST_CONFLICT, "File/thư mục cùng tên đã tồn tại (chỉ trưởng nhóm được xóa/ghi đè)", NULL);

    /* File tạm .part trong data/parts: giữ lại khi mất kết nối để upload tiếp */
    part_path(gid, c->user, rel, part, sizeof part);
    int fd = open(part, O_RDWR | O_CREAT, 0644);
    if (fd < 0) return reply(c, ST_SERVERERR, "Không tạo được file tạm", NULL);
    /* flock: ngăn hai kết nối cùng ghi một file tạm */
    if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
        close(fd);
        return reply(c, ST_CONFLICT, "File này đang được upload ở một kết nối khác", NULL);
    }
    struct stat st;
    fstat(fd, &st);
    uint64_t offset = (uint64_t)st.st_size;
    if (offset > size) {
        if (ftruncate(fd, 0) < 0) { /* bỏ qua */ }
        offset = 0;
    }
    struct statvfs vs;
    if (fstatvfs(fd, &vs) == 0) {
        uint64_t avail = (uint64_t)vs.f_bavail * (uint64_t)vs.f_frsize;
        if (size - offset > avail) {
            close(fd);
            return reply(c, ST_NOSPACE, "Server không đủ dung lượng đĩa", NULL);
        }
    }

    sha256_ctx h;
    sha256_init(&h);
    if (offset > 0 && hash_prefix(fd, offset, &h) < 0) {
        if (ftruncate(fd, 0) < 0) { /* bỏ qua */ }
        offset = 0;
        sha256_init(&h);
    }
    lseek(fd, (off_t)offset, SEEK_SET);

    char offs[32];
    snprintf(offs, sizeof offs, "%llu", (unsigned long long)offset);
    reply(c, ST_READY, "READY", offs);

    uint64_t got = offset;
    double t0 = now_sec();
    for (;;) {
        frame_t fr;
        int r = recv_frame(c->fd, &fr, FS_MAX_PAYLOAD);
        if (r != FR_OK) {
            /* Mất kết nối / timeout giữa chừng: GIỮ file .part để resume */
            close(fd);
            set_speed(c, got - offset, now_sec() - t0);
            c->last_code = ST_ABORTED;
            snprintf(c->last_msg, sizeof c->last_msg,
                     "Mất kết nối khi đang upload, đã nhận %llu/%llu byte (giữ lại để tiếp tục)",
                     (unsigned long long)got, (unsigned long long)size);
            return -1;
        }
        if (fr.type == FT_DATA) {
            if (got + fr.len > size) {
                frame_free(&fr);
                close(fd);
                unlink(part);
                reply(c, ST_BADREQ, "Dữ liệu gửi lên vượt quá kích thước đã khai báo", NULL);
                return -1;
            }
            if (write_all_fd(fd, fr.data, fr.len) < 0) {
                frame_free(&fr);
                close(fd);
                reply(c, ST_SERVERERR, "Lỗi ghi file trên server", NULL);
                return -1;
            }
            sha256_update(&h, fr.data, fr.len);
            got += fr.len;
            frame_free(&fr);
            continue;
        }
        if (fr.type == FT_ABORT) {
            frame_free(&fr);
            close(fd);
            set_speed(c, got - offset, now_sec() - t0);
            char body[32];
            snprintf(body, sizeof body, "%llu", (unsigned long long)got);
            return reply(c, ST_ABORTED, "Đã tạm dừng upload, phần đã nhận được giữ lại để tiếp tục", body);
        }
        if (fr.type == FT_END) {
            char hex[65];
            sha256_final_hex(&h, hex);
            int ok_hash = fr.len == 64 && strncasecmp(fr.data, hex, 64) == 0;
            frame_free(&fr);
            set_speed(c, got - offset, now_sec() - t0);
            if (got != size) {
                close(fd);
                unlink(part);
                return reply(c, ST_BADREQ, "Kích thước nhận được không khớp với khai báo", NULL);
            }
            if (!ok_hash) {
                close(fd);
                unlink(part);
                return reply(c, ST_CHECKSUM, "Sai checksum SHA-256, file đã bị hủy", NULL);
            }
            /* Hoàn tất: rename() nguyên tử từ file tạm sang vị trí đích */
            pthread_mutex_lock(&g_fs);
            int code = ST_OK;
            if (fs_exists(full)) code = ST_CONFLICT;
            else if (rename(part, full) < 0) code = errno == ENOENT ? ST_NOTFOUND : ST_SERVERERR;
            pthread_mutex_unlock(&g_fs);
            close(fd);
            if (code != ST_OK) {
                unlink(part);
                return reply(c, code, code == ST_CONFLICT ? "File cùng tên vừa được tạo bởi người khác"
                                                          : "Không lưu được file (thư mục đích đã bị xóa?)", NULL);
            }
            char body[96];
            snprintf(body, sizeof body, "%llu\n%s", (unsigned long long)size, hex);
            return reply(c, ST_OK, "Upload thành công, SHA-256 khớp", body);
        }
        /* Frame khác (REQ...) khi đang nhận dữ liệu: vi phạm giao thức */
        frame_free(&fr);
        close(fd);
        reply(c, ST_BADREQ, "Sai giao thức: đang trong phiên truyền file", NULL);
        return -1;
    }
}

/* ------------------------------------------------------------------------ */
/* DOWNLOAD: server -> client                                                */
/*                                                                           */
/*  C: REQ  DOWNLOAD\nnhóm\nđường_dẫn\noffset                                 */
/*  S: RES  150\nREADY\nkích_thước\noffset                                    */
/*  S: DATA ... DATA                                                          */
/*  S: END  sha256_hex(toàn bộ file)                                          */
/*  (client có thể gửi ABORT bất kỳ lúc nào -> server dừng và gửi ABORT)       */
/* ------------------------------------------------------------------------ */

static int h_download(conn_t *c, char **f)
{
    int gid;
    uint64_t offset;
    char rel[FS_PATH_MAX + 1], full[PATH_MAX];
    struct stat st;

    if (need_group(c, f[1], ROLE_MEMBER, &gid) < 0) return 0;
    if (need_path(c, f[2], rel, 0) < 0) return 0;
    if (parse_u64(f[3], &offset) < 0) return reply(c, ST_BADREQ, "Offset không hợp lệ", NULL);
    group_path(gid, rel, full, sizeof full);
    if (lstat(full, &st) < 0) return reply(c, ST_NOTFOUND, "File không tồn tại", NULL);
    if (S_ISDIR(st.st_mode)) return reply(c, ST_BADREQ, "Đây là thư mục, không thể tải về như file", NULL);
    int fd = open(full, O_RDONLY);
    if (fd < 0) return reply(c, ST_NOTFOUND, "Không mở được file", NULL);
    fstat(fd, &st);
    uint64_t size = (uint64_t)st.st_size;
    if (offset > size) {
        close(fd);
        return reply(c, ST_BADREQ, "Offset lớn hơn kích thước file", NULL);
    }

    sha256_ctx h;
    sha256_init(&h);
    if (offset > 0 && hash_prefix(fd, offset, &h) < 0) {
        close(fd);
        return reply(c, ST_SERVERERR, "Lỗi đọc file", NULL);
    }
    /* hash_prefix dùng pread() (không dịch con trỏ file) -> phải tự lseek tới offset */
    if (lseek(fd, (off_t)offset, SEEK_SET) < 0) {
        close(fd);
        return reply(c, ST_SERVERERR, "Lỗi định vị file", NULL);
    }
    char body[64];
    snprintf(body, sizeof body, "%llu\n%llu", (unsigned long long)size, (unsigned long long)offset);
    reply(c, ST_READY, "READY", body);

    char *buf = malloc(FS_CHUNK);
    uint64_t sent = offset;
    double t0 = now_sec();
    while (sent < size) {
        /* TCP là song công (full-duplex): trong lúc server gửi, client vẫn có thể
         * gửi ABORT. Dùng poll() với timeout 0 để kiểm tra mà không bị chặn. */
        struct pollfd p = { .fd = c->fd, .events = POLLIN, .revents = 0 };
        if (poll(&p, 1, 0) > 0) {
            frame_t fr;
            int r = recv_frame(c->fd, &fr, FS_MAX_PAYLOAD);
            int is_abort = r == FR_OK && fr.type == FT_ABORT;
            if (r == FR_OK) frame_free(&fr);
            if (!is_abort) {
                free(buf);
                close(fd);
                return -1;
            }
            send_frame(c->fd, FT_ABORT, "client abort", 12);
            free(buf);
            close(fd);
            set_speed(c, sent - offset, now_sec() - t0);
            c->last_code = ST_ABORTED;
            snprintf(c->last_msg, sizeof c->last_msg, "Client tạm dừng tải tại byte %llu/%llu",
                     (unsigned long long)sent, (unsigned long long)size);
            return 0;
        }
        size_t want = size - sent > FS_CHUNK ? FS_CHUNK : (size_t)(size - sent);
        ssize_t r = read(fd, buf, want);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) {
            send_frame(c->fd, FT_ABORT, "read error", 10);
            free(buf);
            close(fd);
            c->last_code = ST_SERVERERR;
            snprintf(c->last_msg, sizeof c->last_msg, "Lỗi đọc file khi đang gửi");
            return 0;
        }
        sha256_update(&h, buf, (size_t)r);
        if (send_frame(c->fd, FT_DATA, buf, (uint32_t)r) < 0) {   /* client mất kết nối */
            free(buf);
            close(fd);
            set_speed(c, sent - offset, now_sec() - t0);
            c->last_code = ST_ABORTED;
            snprintf(c->last_msg, sizeof c->last_msg, "Mất kết nối khi đang gửi file");
            return -1;
        }
        sent += (uint64_t)r;
    }
    free(buf);
    close(fd);
    char hex[65];
    sha256_final_hex(&h, hex);
    send_frame(c->fd, FT_END, hex, 64);
    set_speed(c, sent - offset, now_sec() - t0);
    c->last_code = ST_OK;
    snprintf(c->last_msg, sizeof c->last_msg, "Đã gửi file");
    return 0;
}

/* ======================================================================== */
/* Điều phối lệnh                                                            */
/* ======================================================================== */

typedef int (*handler_fn)(conn_t *, char **);

static const struct {
    const char *name;
    handler_fn  fn;
    int         auth;    /* cần đăng nhập */
    int         nargs;   /* số tham số    */
} CMDS[] = {
    { "PING",            h_ping,            0, 0 },
    { "REGISTER",        h_register,        0, 2 },
    { "LOGIN",           h_login,           0, 2 },
    { "LOGOUT",          h_logout,          1, 0 },
    { "WHOAMI",          h_whoami,          1, 0 },
    { "PASSWD",          h_passwd,          1, 2 },
    { "GROUP_CREATE",    h_group_create,    1, 1 },
    { "GROUP_LIST",      h_group_list,      1, 0 },
    { "MEMBER_LIST",     h_member_list,     1, 1 },
    { "JOIN_REQUEST",    h_join_request,    1, 1 },
    { "REQUEST_LIST",    h_request_list,    1, 1 },
    { "REQUEST_APPROVE", h_request_approve, 1, 2 },
    { "REQUEST_REJECT",  h_request_reject,  1, 2 },
    { "INVITE",          h_invite,          1, 2 },
    { "INVITE_LIST",     h_invite_list,     1, 0 },
    { "INVITE_ACCEPT",   h_invite_accept,   1, 1 },
    { "INVITE_DECLINE",  h_invite_decline,  1, 1 },
    { "LEAVE",           h_leave,           1, 1 },
    { "KICK",            h_kick,            1, 2 },
    { "LIST",            h_list,            1, 2 },
    { "MKDIR",           h_mkdir,           1, 2 },
    { "UPLOAD",          h_upload,          1, 3 },
    { "DOWNLOAD",        h_download,        1, 3 },
    { "RENAME",          h_rename,          1, 3 },
    { "DELETE",          h_delete,          1, 2 },
    { "COPY",            h_copy,            1, 3 },
    { "MOVE",            h_move,            1, 3 },
};

static void log_request(conn_t *c, char **f, int n, const char *user)
{
    sbuf_t b;
    sb_init(&b);
    int secret_from = !strcmp(f[0], "PASSWD") ? 1
                    : (!strcmp(f[0], "LOGIN") || !strcmp(f[0], "REGISTER")) ? 2 : 99;
    sb_printf(&b, "[%s] %s %.32s", c->addr, user[0] ? user : "-", f[0]);
    for (int i = 1; i < n && i < 6; i++) {
        if (i >= secret_from) sb_puts(&b, " ***");            /* không ghi mật khẩu */
        else sb_printf(&b, " \"%.120s\"", f[i]);
    }
    sb_printf(&b, " -> %d %s", c->last_code, c->last_msg);
    if (c->extra[0]) sb_printf(&b, " (%s)", c->extra);
    log_write("%s", b.p);
    sb_free(&b);
}

static int dispatch(conn_t *c, char **f, int n)
{
    char user[FS_NAME_MAX + 1];
    snprintf(user, sizeof user, "%s", c->authed ? c->user : "");
    c->last_code = 0;
    c->last_msg[0] = '\0';
    c->extra[0] = '\0';

    int idx = -1, rc = 0;
    for (size_t i = 0; i < sizeof CMDS / sizeof CMDS[0]; i++)
        if (strcmp(CMDS[i].name, f[0]) == 0) idx = (int)i;

    if (idx < 0) reply(c, ST_BADREQ, "Lệnh không hợp lệ", NULL);
    else if (n - 1 != CMDS[idx].nargs)
        replyf(c, ST_BADREQ, "Lệnh %s cần đúng %d tham số", CMDS[idx].name, CMDS[idx].nargs);
    else if (CMDS[idx].auth && !c->authed) reply(c, ST_UNAUTH, "Bạn cần đăng nhập trước", NULL);
    else rc = CMDS[idx].fn(c, f);

    if (!user[0] && c->authed) snprintf(user, sizeof user, "%s", c->user);
    if (!user[0] && idx >= 0 && !strcmp(f[0], "LOGIN") && n > 1) snprintf(user, sizeof user, "%.32s", f[1]);
    if (idx < 0 || strcmp(f[0], "PING") != 0) log_request(c, f, n, user);
    return rc;
}

/* Luồng phục vụ một client: đọc frame -> xử lý lệnh -> lặp lại */
void *client_thread(void *arg)
{
    conn_t *c = arg;
    const char *reason = "client đóng kết nối";

    set_tcp_options(c->fd);
    set_socket_timeout(c->fd, g_idle_timeout);
    log_write("[%s] CONNECT (đang phục vụ %d kết nối)", c->addr, atomic_load(&g_active_clients));
    send_response(c->fd, ST_OK, FS_PROTO_NAME " sẵn sàng", NULL);      /* lời chào */

    for (;;) {
        frame_t fr;
        int r = recv_frame(c->fd, &fr, FS_MAX_PAYLOAD);
        if (r == FR_EOF) break;
        if (r == FR_ERR) {
            reason = (errno == EAGAIN || errno == EWOULDBLOCK) ? "quá thời gian chờ (idle timeout)"
                                                               : "mất kết nối / lỗi socket";
            break;
        }
        if (r == FR_TOOBIG) {
            send_response(c->fd, ST_TOOLARGE, "Frame vượt quá giới hạn 1 MiB", NULL);
            reason = "frame quá lớn";
            break;
        }
        if (r == FR_BADTYPE) {
            send_response(c->fd, ST_BADREQ, "Loại frame không hợp lệ", NULL);
            reason = "frame sai định dạng";
            break;
        }
        if (fr.type == FT_ABORT) {             /* ABORT đến muộn sau khi file đã gửi xong */
            frame_free(&fr);
            continue;
        }
        if (fr.type != FT_REQ || fr.len == 0) {
            frame_free(&fr);
            send_response(c->fd, ST_BADREQ, "Sai giao thức: cần frame yêu cầu (REQ)", NULL);
            reason = "sai giao thức";
            break;
        }
        char **f;
        int n = split_lines(fr.data, &f);
        int rc = f ? dispatch(c, f, n) : -1;
        free(f);
        frame_free(&fr);
        if (rc < 0) {
            reason = "kết nối bị ngắt trong lúc truyền file";
            break;
        }
    }

    if (c->authed) {                            /* dọn phiên khi client rời đi */
        pthread_mutex_lock(&g_db);
        db_session_remove(c->sid);
        pthread_mutex_unlock(&g_db);
    }
    log_write("[%s] %s DISCONNECT: %s", c->addr, c->authed ? c->user : "-", reason);
    close(c->fd);
    atomic_fetch_sub(&g_active_clients, 1);
    free(c);
    return NULL;
}
