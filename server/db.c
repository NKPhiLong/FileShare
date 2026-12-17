#include "db.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

pthread_mutex_t g_db = PTHREAD_MUTEX_INITIALIZER;

user_t    *g_users;    int g_nusers;    static int cap_users;
group_t   *g_groups;   int g_ngroups;   static int cap_groups;
member_t  *g_members;  int g_nmembers;  static int cap_members;
pending_t *g_pending;  int g_npending;  static int cap_pending;
session_t *g_sessions; int g_nsessions; static int cap_sessions;

static char g_dir[PATH_MAX];
static int  g_next_gid = 1;

/* Mở rộng mảng động khi đầy */
#define GROW(arr, n, cap)                                              \
    do {                                                               \
        if ((n) >= (cap)) {                                            \
            int nc_ = (cap) ? (cap) * 2 : 16;                          \
            void *np_ = realloc((arr), sizeof(*(arr)) * (size_t)nc_);  \
            if (!np_) { perror("realloc"); exit(1); }                  \
            (arr) = np_;                                               \
            (cap) = nc_;                                               \
        }                                                              \
    } while (0)

#define COPYSTR(dst, src) snprintf((dst), sizeof(dst), "%s", (src))

const char *db_dir(void) { return g_dir; }

/* ------------------------------------------------------------------------ */
/* Đọc / ghi file                                                            */
/* ------------------------------------------------------------------------ */

static void file_path(const char *name, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", g_dir, name);
}

/* Tách một dòng "a|b|c" thành các trường */
static int split_bar(char *line, char **f, int max)
{
    int n = 0;
    line[strcspn(line, "\r\n")] = '\0';
    if (!*line) return 0;
    f[n++] = line;
    for (char *p = line; *p && n < max; p++) {
        if (*p == '|') {
            *p = '\0';
            f[n++] = p + 1;
        }
    }
    return n;
}

static void load_users(void)
{
    char path[PATH_MAX], line[512];
    file_path("users.db", path, sizeof path);
    FILE *fp = fopen(path, "r");
    if (!fp) return;
    while (fgets(line, sizeof line, fp)) {
        char *f[8];
        if (split_bar(line, f, 8) < 4) continue;
        GROW(g_users, g_nusers, cap_users);
        user_t *u = &g_users[g_nusers++];
        memset(u, 0, sizeof *u);
        COPYSTR(u->name, f[0]);
        COPYSTR(u->salt, f[1]);
        COPYSTR(u->hash, f[2]);
        u->created = (time_t)atoll(f[3]);
    }
    fclose(fp);
}

static void load_groups(void)
{
    char path[PATH_MAX], line[512];
    file_path("groups.db", path, sizeof path);
    FILE *fp = fopen(path, "r");
    if (!fp) return;
    while (fgets(line, sizeof line, fp)) {
        char *f[8];
        if (split_bar(line, f, 8) < 4) continue;
        GROW(g_groups, g_ngroups, cap_groups);
        group_t *g = &g_groups[g_ngroups++];
        memset(g, 0, sizeof *g);
        g->id = atoi(f[0]);
        COPYSTR(g->name, f[1]);
        COPYSTR(g->leader, f[2]);
        g->created = (time_t)atoll(f[3]);
        if (g->id >= g_next_gid) g_next_gid = g->id + 1;
    }
    fclose(fp);
}

static void load_members(void)
{
    char path[PATH_MAX], line[512];
    file_path("members.db", path, sizeof path);
    FILE *fp = fopen(path, "r");
    if (!fp) return;
    while (fgets(line, sizeof line, fp)) {
        char *f[8];
        if (split_bar(line, f, 8) < 3) continue;
        GROW(g_members, g_nmembers, cap_members);
        member_t *m = &g_members[g_nmembers++];
        memset(m, 0, sizeof *m);
        m->gid = atoi(f[0]);
        COPYSTR(m->user, f[1]);
        m->joined = (time_t)atoll(f[2]);
    }
    fclose(fp);
}

static void load_pending(void)
{
    char path[PATH_MAX], line[512];
    file_path("pending.db", path, sizeof path);
    FILE *fp = fopen(path, "r");
    if (!fp) return;
    while (fgets(line, sizeof line, fp)) {
        char *f[8];
        if (split_bar(line, f, 8) < 5) continue;
        GROW(g_pending, g_npending, cap_pending);
        pending_t *p = &g_pending[g_npending++];
        memset(p, 0, sizeof *p);
        p->gid = atoi(f[0]);
        COPYSTR(p->user, f[1]);
        p->type = f[2][0];
        COPYSTR(p->by, f[3]);
        p->time = (time_t)atoll(f[4]);
    }
    fclose(fp);
}

/* Ghi nguyên tử: ghi vào file .tmp rồi rename() đè lên file cũ */
static FILE *open_tmp(const char *name, char *tmp, size_t n)
{
    snprintf(tmp, n, "%s/%s.tmp", g_dir, name);
    return fopen(tmp, "w");
}

static int commit_tmp(FILE *fp, const char *tmp, const char *name)
{
    char path[PATH_MAX];
    if (fclose(fp) != 0) return -1;
    file_path(name, path, sizeof path);
    return rename(tmp, path);
}

int db_save_users(void)
{
    char tmp[PATH_MAX];
    FILE *fp = open_tmp("users.db", tmp, sizeof tmp);
    if (!fp) return -1;
    for (int i = 0; i < g_nusers; i++)
        fprintf(fp, "%s|%s|%s|%lld\n", g_users[i].name, g_users[i].salt,
                g_users[i].hash, (long long)g_users[i].created);
    return commit_tmp(fp, tmp, "users.db");
}

int db_save_groups(void)
{
    char tmp[PATH_MAX];
    FILE *fp = open_tmp("groups.db", tmp, sizeof tmp);
    if (!fp) return -1;
    for (int i = 0; i < g_ngroups; i++)
        fprintf(fp, "%d|%s|%s|%lld\n", g_groups[i].id, g_groups[i].name,
                g_groups[i].leader, (long long)g_groups[i].created);
    return commit_tmp(fp, tmp, "groups.db");
}

int db_save_members(void)
{
    char tmp[PATH_MAX];
    FILE *fp = open_tmp("members.db", tmp, sizeof tmp);
    if (!fp) return -1;
    for (int i = 0; i < g_nmembers; i++)
        fprintf(fp, "%d|%s|%lld\n", g_members[i].gid, g_members[i].user,
                (long long)g_members[i].joined);
    return commit_tmp(fp, tmp, "members.db");
}

int db_save_pending(void)
{
    char tmp[PATH_MAX];
    FILE *fp = open_tmp("pending.db", tmp, sizeof tmp);
    if (!fp) return -1;
    for (int i = 0; i < g_npending; i++)
        fprintf(fp, "%d|%s|%c|%s|%lld\n", g_pending[i].gid, g_pending[i].user,
                g_pending[i].type, g_pending[i].by, (long long)g_pending[i].time);
    return commit_tmp(fp, tmp, "pending.db");
}

void db_save_all(void)
{
    db_save_users();
    db_save_groups();
    db_save_members();
    db_save_pending();
}

static int ensure_dir(const char *p)
{
    if (mkdir(p, 0755) == 0 || errno == EEXIST) return 0;
    perror(p);
    return -1;
}

int db_init(const char *datadir)
{
    char p[PATH_MAX];
    COPYSTR(g_dir, datadir);
    if (ensure_dir(g_dir) < 0) return -1;
    snprintf(p, sizeof p, "%s/groups", g_dir);
    if (ensure_dir(p) < 0) return -1;
    snprintf(p, sizeof p, "%s/parts", g_dir);
    if (ensure_dir(p) < 0) return -1;
    load_users();
    load_groups();
    load_members();
    load_pending();
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Truy vấn (yêu cầu giữ g_db)                                               */
/* ------------------------------------------------------------------------ */

user_t *db_user_find(const char *name)
{
    for (int i = 0; i < g_nusers; i++)
        if (strcmp(g_users[i].name, name) == 0) return &g_users[i];
    return NULL;
}

user_t *db_user_add(const char *name, const char *salt, const char *hash)
{
    GROW(g_users, g_nusers, cap_users);
    user_t *u = &g_users[g_nusers++];
    memset(u, 0, sizeof *u);
    COPYSTR(u->name, name);
    COPYSTR(u->salt, salt);
    COPYSTR(u->hash, hash);
    u->created = time(NULL);
    return u;
}

group_t *db_group_find(const char *name)
{
    for (int i = 0; i < g_ngroups; i++)
        if (strcmp(g_groups[i].name, name) == 0) return &g_groups[i];
    return NULL;
}

group_t *db_group_by_id(int id)
{
    for (int i = 0; i < g_ngroups; i++)
        if (g_groups[i].id == id) return &g_groups[i];
    return NULL;
}

group_t *db_group_add(const char *name, const char *leader)
{
    GROW(g_groups, g_ngroups, cap_groups);
    group_t *g = &g_groups[g_ngroups++];
    memset(g, 0, sizeof *g);
    g->id = g_next_gid++;
    COPYSTR(g->name, name);
    COPYSTR(g->leader, leader);
    g->created = time(NULL);
    return g;
}

member_t *db_member_find(int gid, const char *user)
{
    for (int i = 0; i < g_nmembers; i++)
        if (g_members[i].gid == gid && strcmp(g_members[i].user, user) == 0)
            return &g_members[i];
    return NULL;
}

void db_member_add(int gid, const char *user)
{
    if (db_member_find(gid, user)) return;
    GROW(g_members, g_nmembers, cap_members);
    member_t *m = &g_members[g_nmembers++];
    memset(m, 0, sizeof *m);
    m->gid = gid;
    COPYSTR(m->user, user);
    m->joined = time(NULL);
}

void db_member_remove(int gid, const char *user)
{
    for (int i = 0; i < g_nmembers; i++) {
        if (g_members[i].gid == gid && strcmp(g_members[i].user, user) == 0) {
            memmove(&g_members[i], &g_members[i + 1],
                    sizeof(member_t) * (size_t)(g_nmembers - i - 1));
            g_nmembers--;
            return;
        }
    }
}

int db_member_count(int gid)
{
    int n = 0;
    for (int i = 0; i < g_nmembers; i++)
        if (g_members[i].gid == gid) n++;
    return n;
}

pending_t *db_pending_find(int gid, const char *user, char type)
{
    for (int i = 0; i < g_npending; i++)
        if (g_pending[i].gid == gid && g_pending[i].type == type &&
            strcmp(g_pending[i].user, user) == 0)
            return &g_pending[i];
    return NULL;
}

void db_pending_add(int gid, const char *user, char type, const char *by)
{
    GROW(g_pending, g_npending, cap_pending);
    pending_t *p = &g_pending[g_npending++];
    memset(p, 0, sizeof *p);
    p->gid = gid;
    COPYSTR(p->user, user);
    p->type = type;
    COPYSTR(p->by, by);
    p->time = time(NULL);
}

void db_pending_remove(int gid, const char *user, char type)
{
    for (int i = 0; i < g_npending; i++) {
        if (g_pending[i].gid == gid && g_pending[i].type == type &&
            strcmp(g_pending[i].user, user) == 0) {
            memmove(&g_pending[i], &g_pending[i + 1],
                    sizeof(pending_t) * (size_t)(g_npending - i - 1));
            g_npending--;
            return;
        }
    }
}

session_t *db_session_find(const char *user)
{
    for (int i = 0; i < g_nsessions; i++)
        if (strcmp(g_sessions[i].user, user) == 0) return &g_sessions[i];
    return NULL;
}

session_t *db_session_add(const char *user, const char *addr)
{
    uint8_t rnd[8];
    GROW(g_sessions, g_nsessions, cap_sessions);
    session_t *s = &g_sessions[g_nsessions++];
    memset(s, 0, sizeof *s);
    if (random_bytes(rnd, sizeof rnd) < 0) memset(rnd, 0, sizeof rnd);
    hex_encode(rnd, sizeof rnd, s->sid);
    COPYSTR(s->user, user);
    COPYSTR(s->addr, addr);
    s->login_time = time(NULL);
    return s;
}

void db_session_remove(const char *sid)
{
    for (int i = 0; i < g_nsessions; i++) {
        if (strcmp(g_sessions[i].sid, sid) == 0) {
            memmove(&g_sessions[i], &g_sessions[i + 1],
                    sizeof(session_t) * (size_t)(g_nsessions - i - 1));
            g_nsessions--;
            return;
        }
    }
}
