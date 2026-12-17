#!/usr/bin/env python3
"""
gateway.py - Cầu nối giữa giao diện web và fs_server.

Trình duyệt không mở được kết nối TCP thô, nên cầu nối này nói giao thức
FileShare/1.0 với fs_server thay cho trình duyệt:

    trình duyệt  --HTTP /api-->  gateway.py  --TCP, frame TLV-->  fs_server

* Mỗi người đăng nhập trên trình duyệt tương ứng với đúng MỘT kết nối TCP tới
  server (giống fs_client); cookie fs_session trỏ tới kết nối đó.
* Các lệnh trên một kết nối chạy tuần tự (giao thức hỏi-đáp), nên mỗi kết nối có
  một khóa; trong lúc truyền file, lệnh khác trả 409 "đang bận".
* UPLOAD hai bước: /api/upload/start gửi UPLOAD và trả offset (150 READY),
  /api/upload/data nhận nội dung file và gửi các frame DATA rồi END (SHA-256).
  Trình duyệt ngắt giữa chừng -> gửi ABORT, server giữ file .part để tải tiếp.
* DOWNLOAD: header Range của trình duyệt đổi thành offset của lệnh DOWNLOAD, nên
  nút "Tiếp tục" của trình duyệt tải tiếp được. Bấm Dừng trên giao diện -> gửi
  ABORT ngược chiều trong lúc đang nhận (TCP song công).

Chỉ dùng thư viện chuẩn của Python. Mặc định chỉ lắng nghe 127.0.0.1.
"""
import argparse
import hashlib
import json
import mimetypes
import os
import secrets
import socket
import struct
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

FT_REQ, FT_RES, FT_DATA, FT_END, FT_ABORT = 1, 2, 3, 4, 5
CHUNK = 64 * 1024
MAX_PAYLOAD = 1 << 20
DIST = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'dist')

# Lệnh gửi thẳng qua /api/cmd (các lệnh còn lại có endpoint riêng: LOGIN, REGISTER,
# LOGOUT, UPLOAD, DOWNLOAD)
PLAIN_CMDS = {
    'PING': 0, 'WHOAMI': 0, 'PASSWD': 2,
    'GROUP_CREATE': 1, 'GROUP_LIST': 0, 'MEMBER_LIST': 1, 'JOIN_REQUEST': 1,
    'REQUEST_LIST': 1, 'REQUEST_APPROVE': 2, 'REQUEST_REJECT': 2,
    'INVITE': 2, 'INVITE_LIST': 0, 'INVITE_ACCEPT': 1, 'INVITE_DECLINE': 1,
    'LEAVE': 1, 'KICK': 2,
    'LIST': 2, 'MKDIR': 2, 'RENAME': 3, 'DELETE': 2, 'COPY': 3, 'MOVE': 3,
}


class ProtoError(Exception):
    pass


def parse_server(addr, default):
    """'host:port', '[::1]:9000' hoặc 'host' -> (host, port)."""
    addr = (addr or default).strip()
    if addr.startswith('['):
        host, _, rest = addr[1:].partition(']')
        port = rest.lstrip(':') or '9000'
    elif addr.count(':') == 1:
        host, port = addr.split(':')
    else:
        host, port = addr, '9000'
    return host, int(port)


class Conn:
    """Một kết nối TCP tới fs_server, nói giao thức FileShare/1.0."""

    def __init__(self, host, port):
        self.server = f'{host}:{port}'
        self.s = socket.create_connection((host, port), timeout=10)
        self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.s.settimeout(120)
        self.lock = threading.Lock()
        self.user = None
        self.alive = True
        self.transfer = None          # đang truyền file: dict cho /api/status
        self.cancel = False           # giao diện bấm Dừng
        self.pending_upload = None    # đã nhận 150 READY, chờ /api/upload/data
        code, msg, _ = self.recv_res()        # lời chào
        if code != 200:
            self.close()
            raise ProtoError(msg or f'Server từ chối kết nối ({code})')

    def close(self):
        self.alive = False
        try:
            self.s.close()
        except OSError:
            pass

    def send_frame(self, ftype, payload=b''):
        self.s.sendall(struct.pack('!BI', ftype, len(payload)) + payload)

    def recv_exact(self, n):
        buf = bytearray(n)
        view, pos = memoryview(buf), 0
        while pos < n:
            r = self.s.recv_into(view[pos:], n - pos)
            if r == 0:
                raise ProtoError('Server đã đóng kết nối')
            pos += r
        return buf

    def recv_frame(self):
        ftype, n = struct.unpack('!BI', self.recv_exact(5))
        if n > MAX_PAYLOAD:
            raise ProtoError('Frame quá lớn')
        return ftype, (bytes(self.recv_exact(n)) if n else b'')

    def recv_res(self):
        ftype, data = self.recv_frame()
        if ftype != FT_RES:
            raise ProtoError(f'Cần frame RES, nhận loại {ftype}')
        parts = data.decode('utf-8', 'replace').split('\n')
        return int(parts[0]), (parts[1] if len(parts) > 1 else ''), parts[2:]

    def req(self, *fields):
        self.send_frame(FT_REQ, '\n'.join(fields).encode('utf-8'))
        return self.recv_res()


SESSIONS = {}                 # cookie -> Conn
SESSIONS_LOCK = threading.Lock()


def res_json(code, msg, lines, **extra):
    d = {'code': code, 'msg': msg, 'lines': lines}
    d.update(extra)
    return d


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    server_version = 'FileShareGateway/1.0'
    default_server = '127.0.0.1:9000'
    timeout = 120                              # trình duyệt im lặng quá 120 giây: đóng kết nối HTTP

    def log_request(self, code='-', size='-'):  # gọn: chỉ in yêu cầu lỗi
        if str(code)[:1] in ('4', '5'):
            super().log_request(code, size)

    # ------------------------------------------------------------ tiện ích HTTP
    def send_json(self, status, obj, headers=()):
        body = json.dumps(obj, ensure_ascii=False).encode('utf-8')
        self.send_response(status)
        self.send_header('Content-Type', 'application/json; charset=utf-8')
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        for k, v in headers:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def read_json(self):
        n = int(self.headers.get('Content-Length') or 0)
        if n > MAX_PAYLOAD:
            raise ValueError('Yêu cầu quá lớn')
        try:
            return json.loads(self.rfile.read(n) or b'{}')
        except json.JSONDecodeError:
            raise ValueError('Dữ liệu gửi lên không phải JSON')

    def query(self):
        return {k: v[0] for k, v in urllib.parse.parse_qs(urllib.parse.urlsplit(self.path).query,
                                                           keep_blank_values=True).items()}

    def cookie_token(self):
        for part in (self.headers.get('Cookie') or '').split(';'):
            k, _, v = part.strip().partition('=')
            if k == 'fs_session':
                return v
        return None

    def session(self):
        tok = self.cookie_token()
        with SESSIONS_LOCK:
            c = SESSIONS.get(tok) if tok else None
        if c and not c.alive:
            drop(tok)
            return tok, None
        return tok, c

    def need_session(self):
        tok, c = self.session()
        if not c:
            self.send_json(401, {'error': 'Chưa đăng nhập hoặc kết nối tới server đã đóng', 'lost': True})
        return tok, c

    def acquire(self, c):
        if not c.lock.acquire(timeout=3):
            self.send_json(409, {'error': 'Kết nối đang bận truyền file, hãy thử lại sau khi truyền xong', 'busy': True})
            return False
        return True

    def lost(self, tok, err):
        drop(tok)
        self.send_json(401, {'error': f'Mất kết nối tới server: {err}', 'lost': True})

    # ------------------------------------------------------------ định tuyến
    def route(self):
        return urllib.parse.urlsplit(self.path).path

    def do_GET(self):
        p = self.route()
        if p == '/api/status':
            return self.api_status()
        if p == '/api/download':
            return self.api_download()
        if p.startswith('/api/'):
            return self.send_json(404, {'error': 'Không có API này'})
        return self.static(p)

    def do_POST(self):
        p = self.route()
        try:
            fn = {'/api/login': self.api_login, '/api/register': self.api_register, '/api/logout': self.api_logout,
                  '/api/cmd': self.api_cmd, '/api/upload/start': self.api_upload_start,
                  '/api/upload/data': self.api_upload_data, '/api/transfer/cancel': self.api_cancel}.get(p)
            if not fn:
                return self.send_json(404, {'error': 'Không có API này'})
            fn()
        except ValueError as e:
            self.send_json(400, {'error': str(e)})

    # ------------------------------------------------------------ tài khoản, phiên
    def api_status(self):
        _, c = self.session()
        self.send_json(200, {'loggedIn': bool(c), 'user': c.user if c else None, 'server': c.server if c else None,
                             'defaultServer': self.default_server, 'transfer': c.transfer if c else None})

    def api_register(self):
        b = self.read_json()
        try:
            c = Conn(*parse_server(b.get('server'), self.default_server))
        except (OSError, ProtoError, ValueError) as e:
            return self.send_json(502, {'error': f'Không kết nối được server: {e}'})
        try:
            code, msg, lines = c.req('REGISTER', str(b.get('user', '')), str(b.get('pass', '')))
        except (OSError, ProtoError) as e:
            return self.send_json(502, {'error': f'Mất kết nối tới server: {e}'})
        finally:
            c.close()
        self.send_json(200, res_json(code, msg, lines))

    def api_login(self):
        b = self.read_json()
        old = self.cookie_token()
        try:
            c = Conn(*parse_server(b.get('server'), self.default_server))
        except (OSError, ProtoError, ValueError) as e:
            return self.send_json(502, {'error': f'Không kết nối được server: {e}'})
        try:
            code, msg, lines = c.req('LOGIN', str(b.get('user', '')), str(b.get('pass', '')))
        except (OSError, ProtoError) as e:
            c.close()
            return self.send_json(502, {'error': f'Mất kết nối tới server: {e}'})
        if code != 200:
            c.close()
            return self.send_json(200, res_json(code, msg, lines))
        if old:
            logout_conn(old)
        c.user = str(b.get('user'))
        tok = secrets.token_urlsafe(24)
        with SESSIONS_LOCK:
            SESSIONS[tok] = c
        self.send_json(200, res_json(code, msg, lines, user=c.user, server=c.server),
                       [('Set-Cookie', f'fs_session={tok}; Path=/; HttpOnly; SameSite=Strict')])

    def api_logout(self):
        self.read_json()                       # đọc hết thân yêu cầu để dùng lại kết nối HTTP
        tok = self.cookie_token()
        r = logout_conn(tok) if tok else None
        self.send_json(200, r or {'code': 200, 'msg': 'Đã đăng xuất', 'lines': []},
                       [('Set-Cookie', 'fs_session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict')])

    # ------------------------------------------------------------ lệnh thường
    def api_cmd(self):
        b = self.read_json()
        cmd, args = str(b.get('cmd', '')), b.get('args') or []
        if cmd not in PLAIN_CMDS:
            return self.send_json(400, {'error': f'Lệnh {cmd} không gửi qua /api/cmd'})
        if not isinstance(args, list) or any(not isinstance(a, str) or '\n' in a for a in args):
            return self.send_json(400, {'error': 'Tham số phải là chuỗi, không chứa ký tự xuống dòng'})
        tok, c = self.need_session()
        if not c or not self.acquire(c):
            return
        try:
            t0 = time.perf_counter()
            code, msg, lines = c.req(cmd, *args)
            ms = (time.perf_counter() - t0) * 1000
        except (OSError, ProtoError) as e:
            c.lock.release()
            return self.lost(tok, e)
        c.lock.release()
        self.send_json(200, res_json(code, msg, lines, ms=round(ms, 3)))

    # ------------------------------------------------------------ UPLOAD (2 bước)
    def api_upload_start(self):
        b = self.read_json()
        group, path, size = str(b.get('group', '')), str(b.get('path', '')), b.get('size')
        if not isinstance(size, int) or size < 0:
            raise ValueError('Kích thước file không hợp lệ')
        tok, c = self.need_session()
        if not c or not self.acquire(c):
            return
        try:
            code, msg, lines = c.req('UPLOAD', group, path, str(size))
        except (OSError, ProtoError) as e:
            c.lock.release()
            return self.lost(tok, e)
        if code != 150:
            c.lock.release()
            return self.send_json(200, res_json(code, msg, lines))
        offset = int(lines[0]) if lines else 0
        # Giữ khóa: kết nối đang ở giữa phiên UPLOAD, chờ nội dung file
        c.pending_upload = {'group': group, 'path': path, 'size': size, 'offset': offset, 'at': time.time()}
        c.transfer = {'kind': 'upload', 'group': group, 'path': path, 'size': size, 'offset': offset,
                      'done': offset, 'startedAt': time.time()}
        threading.Thread(target=expire_pending, args=(c,), daemon=True).start()
        self.send_json(200, res_json(code, msg, lines, offset=offset))

    def api_upload_data(self):
        """Thân yêu cầu = TOÀN BỘ file. offset byte đầu chỉ để băm (server đã có), phần sau gửi thành DATA."""
        tok, c = self.need_session()
        if not c:
            return
        n = int(self.headers.get('Content-Length') or -1)
        with PENDING_LOCK:
            pend = c.pending_upload
            if pend and n == pend['size']:
                c.pending_upload = None
        if not pend or n != pend['size']:
            self.close_connection = True               # chưa đọc thân yêu cầu: không dùng lại kết nối HTTP
            if not pend:
                return self.send_json(409, {'error': 'Chưa bắt đầu upload (cần /api/upload/start trước)'})
            return self.send_json(400, {'error': 'Kích thước nội dung khác kích thước đã khai báo'})
        size, offset = pend['size'], pend['offset']
        h, pos, t0 = hashlib.sha256(), 0, time.time()
        try:
            try:
                while pos < size:
                    if c.cancel:
                        raise ConnectionAbortedError('Người dùng tạm dừng')
                    chunk = self.rfile.read(min(CHUNK, size - pos))
                    if not chunk:
                        raise ConnectionAbortedError('Trình duyệt ngắt giữa chừng')
                    h.update(chunk)
                    if pos + len(chunk) > offset:            # phần server chưa có
                        start = max(0, offset - pos)
                        c.send_frame(FT_DATA, chunk[start:])
                    pos += len(chunk)
                    c.transfer['done'] = max(pos, offset)
                c.send_frame(FT_END, h.hexdigest().encode())
                code, msg, lines = c.recv_res()
            except (ConnectionAbortedError, ConnectionResetError, TimeoutError):
                # Trình duyệt tạm dừng/ngắt: gửi ABORT, server trả 499 và giữ lại phần đã nhận (.part)
                self.close_connection = True
                c.send_frame(FT_ABORT, b'stop')
                code, msg, lines = c.recv_res()
                try:
                    self.send_json(200, res_json(code, msg, lines, sent=max(pos, offset)))
                except OSError:
                    pass
                return
        except (OSError, ProtoError) as e:
            return self.lost(tok, e)
        finally:
            c.transfer, c.cancel = None, False
            if c.lock.locked():
                c.lock.release()
        self.send_json(200, res_json(code, msg, lines, seconds=round(time.time() - t0, 2)))

    # ------------------------------------------------------------ DOWNLOAD
    def api_download(self):
        q = self.query()
        group, path = q.get('group', ''), q.get('path', '')
        tok, c = self.need_session()
        if not c or not self.acquire(c):
            return
        try:
            self._download(c, group, path)
        except (OSError, ProtoError):
            drop(tok)
            self.close_connection = True
        finally:
            c.transfer, c.cancel = None, False
            if c.lock.locked():
                c.lock.release()

    def _download(self, c, group, path):
        # Kích thước + thời điểm sửa (LIST thư mục cha) làm ETag để trình duyệt tải tiếp đúng file
        parent, _, name = path.strip('/').rpartition('/')
        code, msg, lines = c.req('LIST', group, parent)
        etag = None
        if code == 200:
            for ln in lines:
                f = ln.split('\t')
                if len(f) == 4 and f[0] == 'F' and f[3] == name:
                    etag = f'"{f[1]}-{f[2]}"'
        offset = 0
        rng = self.headers.get('Range', '')
        if rng.startswith('bytes=') and rng.endswith('-') and rng[6:-1].isdigit():
            if not self.headers.get('If-Range') or self.headers.get('If-Range') == etag:
                offset = int(rng[6:-1])
        code, msg, lines = c.req('DOWNLOAD', group, path, str(offset))
        if code != 150:
            status = {400: 400, 401: 401, 403: 403, 404: 404}.get(code, 502)
            if code == 400 and offset:
                status = 416
            return self.send_json(status, {'error': msg, 'code': code})
        size, offset = int(lines[0]), int(lines[1])
        c.transfer = {'kind': 'download', 'group': group, 'path': path, 'size': size, 'offset': offset,
                      'done': offset, 'startedAt': time.time()}
        self.send_response(206 if offset else 200)
        self.send_header('Content-Type', mimetypes.guess_type(name)[0] or 'application/octet-stream')
        self.send_header('Content-Length', str(size - offset))
        self.send_header('Content-Disposition', "attachment; filename*=UTF-8''" + urllib.parse.quote(name))
        self.send_header('Accept-Ranges', 'bytes')
        if etag:
            self.send_header('ETag', etag)
        if offset:
            self.send_header('Content-Range', f'bytes {offset}-{size - 1}/{size}')
        self.end_headers()
        h = hashlib.sha256() if offset == 0 else None
        aborted = False
        while True:
            ftype, d = c.recv_frame()
            if ftype == FT_DATA:
                if aborted:
                    continue                          # DATA còn trên đường sau khi gửi ABORT
                if h:
                    h.update(d)
                try:
                    self.wfile.write(d)
                    c.transfer['done'] += len(d)
                except OSError:
                    aborted = True                    # trình duyệt hủy tải
                if c.cancel:
                    aborted = True                    # giao diện bấm Dừng
                if aborted:
                    c.send_frame(FT_ABORT, b'stop')   # ABORT ngược chiều trong lúc đang nhận
            elif ftype in (FT_END, FT_ABORT):
                if ftype == FT_END and h and d.decode() != h.hexdigest():
                    aborted = True                    # sai SHA-256: cắt kết nối, trình duyệt báo lỗi
                if aborted:
                    self.close_connection = True      # file dở dang: trình duyệt báo lỗi, "Tiếp tục" dùng Range
                    try:
                        self.connection.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        pass
                return
            else:
                raise ProtoError(f'Frame loại {ftype} khi đang tải')

    def api_cancel(self):
        self.read_json()
        _, c = self.session()
        if c and c.pending_upload:
            abort_pending(c)                   # đã nhận 150 READY nhưng chưa có dữ liệu: ABORT ngay
        elif c and c.transfer:
            c.cancel = True                    # đang truyền: vòng gửi/nhận thấy cờ thì gửi ABORT
        self.send_json(200, {'ok': True})

    # ------------------------------------------------------------ giao diện đã build
    def static(self, p):
        rel = os.path.normpath(urllib.parse.unquote(p)).lstrip('/')
        full = os.path.join(DIST, rel)
        if not rel or rel == '.' or not os.path.isfile(full) or not full.startswith(DIST + os.sep):
            full = os.path.join(DIST, 'index.html')
        if not os.path.isfile(full):
            return self.send_json(404, {'error': 'Chưa build giao diện: chạy "npm run build" trong thư mục gui'})
        with open(full, 'rb') as f:
            data = f.read()
        self.send_response(200)
        self.send_header('Content-Type', mimetypes.guess_type(full)[0] or 'application/octet-stream')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)


def drop(tok):
    with SESSIONS_LOCK:
        c = SESSIONS.pop(tok, None)
    if c:
        c.close()


def logout_conn(tok):
    with SESSIONS_LOCK:
        c = SESSIONS.pop(tok, None)
    if not c:
        return None
    r = None
    if c.lock.acquire(timeout=3):
        try:
            code, msg, lines = c.req('LOGOUT')
            r = res_json(code, msg, lines)
        except (OSError, ProtoError):
            pass
        c.lock.release()
    c.close()
    return r


PENDING_LOCK = threading.Lock()


def abort_pending(c, only_if=None):
    """Phiên UPLOAD đang chờ dữ liệu: gửi ABORT (server trả 499, giữ .part), nhả kết nối."""
    with PENDING_LOCK:
        pend = c.pending_upload
        if not pend or (only_if is not None and pend is not only_if):
            return
        c.pending_upload = None
    try:
        c.send_frame(FT_ABORT, b'stop')
        c.recv_res()
    except (OSError, ProtoError):
        c.close()
    c.transfer = None
    if c.lock.locked():
        c.lock.release()


def expire_pending(c):
    """Đã nhận 150 READY nhưng trình duyệt không gửi dữ liệu trong 30 giây: tự ABORT."""
    pend = c.pending_upload
    time.sleep(30)
    abort_pending(c, only_if=pend)


def main():
    ap = argparse.ArgumentParser(description='Cầu nối HTTP cho giao diện FileShare')
    ap.add_argument('--port', type=int, default=8100, help='cổng HTTP (mặc định 8100)')
    ap.add_argument('--bind', default='127.0.0.1', help='địa chỉ lắng nghe (mặc định 127.0.0.1)')
    ap.add_argument('--server', default='127.0.0.1:9000', help='fs_server mặc định trên màn đăng nhập')
    a = ap.parse_args()
    Handler.default_server = a.server
    httpd = ThreadingHTTPServer((a.bind, a.port), Handler)
    httpd.daemon_threads = True
    print(f'FileShare gateway: http://{a.bind}:{a.port}  (fs_server mặc định {a.server})', flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        for tok in list(SESSIONS):
            logout_conn(tok)


if __name__ == '__main__':
    main()
