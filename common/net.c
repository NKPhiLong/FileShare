/*
 * net.c - Hiện thực truyền dòng, framing TLV và các tiện ích socket.
 */
#include "net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <unistd.h>

/* Linux: MSG_NOSIGNAL để send() không sinh SIGPIPE khi bên kia đã đóng.
 * macOS không có cờ này -> dùng SO_NOSIGPIPE (set_tcp_options) + bỏ qua SIGPIPE. */
#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif

/* ------------------------------------------------------------------------ */
/* Gửi / nhận đủ byte                                                        */
/* ------------------------------------------------------------------------ */

ssize_t send_all(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    size_t left = len;
    while (left > 0) {
        ssize_t n = send(fd, p, left, SEND_FLAGS);
        if (n < 0) {
            if (errno == EINTR) continue;     /* bị tín hiệu ngắt -> gửi lại */
            return -1;
        }
        p += n;                               /* send() có thể gửi THIẾU */
        left -= (size_t)n;
    }
    return (ssize_t)len;
}

/* Trả 1: nhận đủ; 0: bên kia đóng trước khi có byte nào; -1: lỗi/timeout/đóng giữa chừng */
int recv_all(int fd, void *buf, size_t len)
{
    char *p = buf;
    size_t got = 0;
    while (got < len) {
        ssize_t n = recv(fd, p + got, len - got, 0);
        if (n == 0) return got == 0 ? 0 : -1;      /* FIN từ phía bên kia */
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;                              /* EAGAIN = hết SO_RCVTIMEO */
        }
        got += (size_t)n;                           /* recv() có thể nhận THIẾU */
    }
    return 1;
}

/* ------------------------------------------------------------------------ */
/* Framing TLV                                                               */
/* ------------------------------------------------------------------------ */

/*
 * Gửi header + payload bằng MỘT lời gọi sendmsg() (gather write / writev).
 * Tránh tình huống "write-write-read": gửi header và payload thành 2 lần
 * send() nhỏ có thể bị thuật toán Nagle + delayed ACK làm trễ ~40-200ms.
 */
int send_frame(int fd, uint8_t type, const void *data, uint32_t len)
{
    unsigned char hdr[FS_HDR_LEN];
    uint32_t nlen = htonl(len);                     /* host -> network byte order */
    hdr[0] = type;
    memcpy(hdr + 1, &nlen, 4);

    struct iovec iov[2];
    iov[0].iov_base = hdr;
    iov[0].iov_len  = FS_HDR_LEN;
    iov[1].iov_base = (void *)data;
    iov[1].iov_len  = len;
    struct iovec *v = iov;
    int cnt = len > 0 ? 2 : 1;

    while (cnt > 0) {
        struct msghdr mh;
        memset(&mh, 0, sizeof mh);
        mh.msg_iov = v;
        mh.msg_iovlen = cnt;
        ssize_t n = sendmsg(fd, &mh, SEND_FLAGS);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        /* gửi thiếu: bỏ qua phần đã gửi, tiếp tục với phần còn lại */
        while (cnt > 0 && (size_t)n >= v->iov_len) {
            n -= (ssize_t)v->iov_len;
            v++;
            cnt--;
        }
        if (cnt > 0) {
            v->iov_base = (char *)v->iov_base + n;
            v->iov_len -= (size_t)n;
        }
    }
    return 0;
}

int recv_frame(int fd, frame_t *fr, uint32_t max_len)
{
    unsigned char hdr[FS_HDR_LEN];
    uint32_t nlen;

    fr->type = 0;
    fr->len = 0;
    fr->data = NULL;

    int r = recv_all(fd, hdr, FS_HDR_LEN);          /* 1) đọc đủ 5 byte header */
    if (r == 0) return FR_EOF;
    if (r < 0) return FR_ERR;

    memcpy(&nlen, hdr + 1, 4);
    fr->type = hdr[0];
    fr->len = ntohl(nlen);                          /* network -> host byte order */

    if (fr->type < FT_REQ || fr->type > FT_ABORT) return FR_BADTYPE;
    if (fr->len > max_len) return FR_TOOBIG;        /* không tin dữ liệu từ mạng */

    fr->data = malloc((size_t)fr->len + 1);
    if (!fr->data) return FR_ERR;
    if (fr->len > 0 && recv_all(fd, fr->data, fr->len) != 1) {   /* 2) đọc đủ payload */
        free(fr->data);
        fr->data = NULL;
        return FR_ERR;
    }
    fr->data[fr->len] = '\0';
    return FR_OK;
}

void frame_free(frame_t *fr)
{
    free(fr->data);
    fr->data = NULL;
}

/* ------------------------------------------------------------------------ */
/* Tiện ích socket                                                           */
/* ------------------------------------------------------------------------ */

void sockaddr_to_str(const struct sockaddr *sa, char *out, size_t outlen)
{
    char ip[INET6_ADDRSTRLEN] = "?";
    if (sa->sa_family == AF_INET) {
        const struct sockaddr_in *s4 = (const struct sockaddr_in *)(const void *)sa;
        inet_ntop(AF_INET, &s4->sin_addr, ip, sizeof ip);
        snprintf(out, outlen, "%s:%d", ip, ntohs(s4->sin_port));
    } else if (sa->sa_family == AF_INET6) {
        const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)(const void *)sa;
        if (IN6_IS_ADDR_V4MAPPED(&s6->sin6_addr)) {
            /* client IPv4 kết nối vào socket IPv6 dual-stack: ::ffff:a.b.c.d */
            inet_ntop(AF_INET, &s6->sin6_addr.s6_addr[12], ip, sizeof ip);
            snprintf(out, outlen, "%s:%d", ip, ntohs(s6->sin6_port));
        } else {
            inet_ntop(AF_INET6, &s6->sin6_addr, ip, sizeof ip);
            snprintf(out, outlen, "[%s]:%d", ip, ntohs(s6->sin6_port));
        }
    } else {
        snprintf(out, outlen, "unknown");
    }
}

/*
 * Tạo socket lắng nghe. Dùng getaddrinfo() để độc lập IPv4/IPv6.
 * Nếu không chỉ định địa chỉ: ưu tiên socket IPv6 dual-stack (IPV6_V6ONLY=0)
 * để nhận được cả client IPv4 lẫn IPv6; nếu không được thì dùng IPv4.
 */
int tcp_listen(const char *bind_addr, const char *port, int backlog,
               char *desc, size_t desclen)
{
    struct addrinfo hints, *res, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    int rc = getaddrinfo(bind_addr, port, &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
        return -1;
    }

    int fd = -1, saved = 0;
    for (int pass = 0; pass < 2 && fd < 0; pass++) {
        for (ai = res; ai && fd < 0; ai = ai->ai_next) {
            if ((pass == 0) != (ai->ai_family == AF_INET6)) continue;
            int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (s < 0) { saved = errno; continue; }
            int on = 1, off = 0;
            /* SO_REUSEADDR: khởi động lại server ngay, không chờ TIME_WAIT */
            setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
            if (ai->ai_family == AF_INET6)
                setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off);
            if (bind(s, ai->ai_addr, ai->ai_addrlen) == 0 && listen(s, backlog) == 0) {
                fd = s;
                if (desc) sockaddr_to_str(ai->ai_addr, desc, desclen);
            } else {
                saved = errno;
                close(s);
            }
        }
    }
    freeaddrinfo(res);
    if (fd < 0) errno = saved;
    return fd;
}

/*
 * Kết nối có timeout: đặt socket non-blocking, connect() trả EINPROGRESS,
 * dùng poll() chờ socket "ghi được", rồi đọc SO_ERROR để biết kết quả bắt tay 3 bước.
 */
int tcp_connect(const char *host, const char *port, int timeout_ms,
                char *desc, size_t desclen)
{
    struct addrinfo hints, *res, *ai;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(host, port, &hints, &res);     /* phân giải tên miền (DNS) */
    if (rc != 0) {
        fprintf(stderr, "Không phân giải được '%s': %s\n", host, gai_strerror(rc));
        return -1;
    }

    int fd = -1, saved = 0;
    for (ai = res; ai && fd < 0; ai = ai->ai_next) {   /* thử lần lượt từng địa chỉ */
        int s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0) { saved = errno; continue; }
        int flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);

        int r = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (r < 0 && errno == EINPROGRESS) {
            struct pollfd p = { .fd = s, .events = POLLOUT, .revents = 0 };
            r = poll(&p, 1, timeout_ms);
            if (r == 1) {
                int err = 0;
                socklen_t el = sizeof err;
                getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el);
                r = err ? -1 : 0;
                if (err) errno = err;
            } else {
                if (r == 0) errno = ETIMEDOUT;
                r = -1;
            }
        }
        if (r == 0) {
            fcntl(s, F_SETFL, flags);                   /* trả về chế độ blocking */
            fd = s;
            if (desc) sockaddr_to_str(ai->ai_addr, desc, desclen);
        } else {
            saved = errno;
            close(s);
        }
    }
    freeaddrinfo(res);
    if (fd < 0) errno = saved;
    return fd;
}

/* SO_RCVTIMEO / SO_SNDTIMEO: recv()/send() trả lỗi EAGAIN nếu quá thời gian */
void set_socket_timeout(int fd, int seconds)
{
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

void set_tcp_options(int fd)
{
    int on = 1;
    /* Tắt Nagle: lệnh/phản hồi nhỏ được gửi ngay, giảm độ trễ tương tác */
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    /* Keep-alive: phát hiện kết nối "chết" (rút cáp, máy treo) */
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
#ifdef SO_NOSIGPIPE
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
}
