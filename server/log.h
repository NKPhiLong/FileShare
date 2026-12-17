#ifndef FS_LOG_H
#define FS_LOG_H

int  log_open(const char *path, int echo);
void log_write(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_close(void);

#endif
