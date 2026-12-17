/*
 * log.c - Ghi nhật ký hoạt động (an toàn đa luồng nhờ mutex riêng).
 * Mỗi dòng: thời gian | địa chỉ client | tài khoản | lệnh | kết quả.
 */
#include "log.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#include "util.h"

static FILE *g_logf;
static int g_echo;
static pthread_mutex_t g_loglock = PTHREAD_MUTEX_INITIALIZER;

int log_open(const char *path, int echo)
{
    g_logf = fopen(path, "a");
    g_echo = echo;
    return g_logf ? 0 : -1;
}

void log_write(const char *fmt, ...)
{
    char ts[32], msg[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    fmt_time(time(NULL), ts, sizeof ts);

    pthread_mutex_lock(&g_loglock);
    if (g_logf) {
        fprintf(g_logf, "%s %s\n", ts, msg);
        fflush(g_logf);
    }
    if (g_echo) {
        printf("%s %s\n", ts, msg);
        fflush(stdout);
    }
    pthread_mutex_unlock(&g_loglock);
}

void log_close(void)
{
    pthread_mutex_lock(&g_loglock);
    if (g_logf) fclose(g_logf);
    g_logf = NULL;
    pthread_mutex_unlock(&g_loglock);
}
