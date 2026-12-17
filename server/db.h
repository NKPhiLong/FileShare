/*
 * db.h - Dữ liệu dùng chung của server: tài khoản, nhóm, thành viên,
 * yêu cầu/lời mời đang chờ, và bảng phiên đăng nhập.
 *
 * Dữ liệu nằm trong RAM, được ghi ra file văn bản (ghi file tạm rồi rename
 * để đảm bảo nguyên tử) mỗi khi thay đổi. Mọi truy cập phải giữ khóa g_db
 * vì nhiều luồng (mỗi client một luồng) cùng đọc/ghi.
 */
#ifndef FS_DB_H
#define FS_DB_H

#include <pthread.h>
#include <time.h>

#include "util.h"

typedef struct {
    char   name[FS_NAME_MAX + 1];
    char   salt[33];
    char   hash[65];
    time_t created;
    int    fails;          /* số lần sai mật khẩu liên tiếp (chỉ trong RAM) */
    time_t locked_until;   /* tạm khóa sau nhiều lần sai                    */
} user_t;

typedef struct {
    int    id;
    char   name[FS_NAME_MAX + 1];
    char   leader[FS_NAME_MAX + 1];
    time_t created;
} group_t;

typedef struct {
    int    gid;
    char   user[FS_NAME_MAX + 1];
    time_t joined;
} member_t;

#define PEND_REQUEST 'R'   /* người dùng xin vào nhóm, chờ trưởng nhóm duyệt */
#define PEND_INVITE  'I'   /* trưởng nhóm mời, chờ người được mời đồng ý    */

typedef struct {
    int    gid;
    char   user[FS_NAME_MAX + 1];
    char   type;
    char   by[FS_NAME_MAX + 1];
    time_t time;
} pending_t;

typedef struct {
    char   sid[17];
    char   user[FS_NAME_MAX + 1];
    char   addr[64];
    time_t login_time;
} session_t;

extern pthread_mutex_t g_db;

extern user_t    *g_users;    extern int g_nusers;
extern group_t   *g_groups;   extern int g_ngroups;
extern member_t  *g_members;  extern int g_nmembers;
extern pending_t *g_pending;  extern int g_npending;
extern session_t *g_sessions; extern int g_nsessions;

int         db_init(const char *datadir);
const char *db_dir(void);

/* Các hàm dưới đây yêu cầu đang giữ g_db */
user_t    *db_user_find(const char *name);
user_t    *db_user_add(const char *name, const char *salt, const char *hash);
group_t   *db_group_find(const char *name);
group_t   *db_group_by_id(int id);
group_t   *db_group_add(const char *name, const char *leader);
member_t  *db_member_find(int gid, const char *user);
void       db_member_add(int gid, const char *user);
void       db_member_remove(int gid, const char *user);
int        db_member_count(int gid);
pending_t *db_pending_find(int gid, const char *user, char type);
void       db_pending_add(int gid, const char *user, char type, const char *by);
void       db_pending_remove(int gid, const char *user, char type);
session_t *db_session_find(const char *user);
session_t *db_session_add(const char *user, const char *addr);
void       db_session_remove(const char *sid);

int db_save_users(void);
int db_save_groups(void);
int db_save_members(void);
int db_save_pending(void);
void db_save_all(void);

#endif
