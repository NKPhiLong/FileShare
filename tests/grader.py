#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Bộ kiểm thử tự động + chấm điểm cho Đề tài 5 - Xây dựng ứng dụng chia sẻ file.

    python3 tests/grader.py              # mặc định file lớn 1024 MB
    python3 tests/grader.py --big-mb 256 # chạy nhanh hơn
    python3 tests/grader.py --keep       # giữ lại dữ liệu server sau khi chạy

Bộ chấm:
  * tự biên dịch (make), khởi động fs_server trên một cổng trống;
  * dùng một client Python ĐỘC LẬP, tự hiện thực giao thức FileShare/1.0 theo
    tài liệu docs/3-giao-thuc.md (không dùng lại mã C) để gửi yêu cầu tới server;
  * chạy client C (fs_client) cho các kịch bản đầu-cuối;
  * ánh xạ mỗi hạng mục trong thang điểm của đề tới một nhóm kiểm thử,
    điểm hạng mục = điểm tối đa x (số kiểm thử đạt / tổng số kiểm thử);
  * in bảng điểm và ghi BAO_CAO_CHAM_DIEM.md ở thư mục gốc dự án.
"""
import argparse
import datetime
import filecmp
import hashlib
import os
import platform
import random
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
import traceback

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SERVER_BIN = os.path.join(ROOT, 'fs_server')
CLIENT_BIN = os.path.join(ROOT, 'fs_client')
WORK = os.path.join(ROOT, 'tests', '.work')

FT_REQ, FT_RES, FT_DATA, FT_END, FT_ABORT = 1, 2, 3, 4, 5
CHUNK = 64 * 1024
MB = 1 << 20

# Thang điểm của đề (sheet "User-Defined Protocol", mã số 5)
REQUIREMENTS = [
    (1, 'Xử lý truyền dòng', 1),
    (2, 'Cài đặt cơ chế vào/ra socket trên server', 2),
    (3, 'Đăng ký và quản lý tài khoản', 2),
    (4, 'Đăng nhập và quản lý phiên', 2),
    (5, 'Kiểm soát quyền truy cập', 2),
    (6, 'Tạo nhóm chia sẻ', 1),
    (7, 'Liệt kê danh sách nhóm', 1),
    (8, 'Liệt kê danh sách thành viên trong nhóm', 1),
    (9, 'Yêu cầu tham gia một nhóm và phê duyệt', 2),
    (10, 'Mời tham gia vào nhóm và phê duyệt', 2),
    (11, 'Rời nhóm', 1),
    (12, 'Xóa thành viên khỏi nhóm', 1),
    (13, 'Liệt kê nội dung thư mục', 2),
    (14, 'Upload/Download file', 2),
    (15, 'Xử lý file có kích thước lớn bất kỳ', 2),
    (16, 'Thao tác với file (sửa tên, xóa, copy, di chuyển)', 2),
    (17, 'Thao tác với thư mục (tạo, sửa tên, xóa, copy, di chuyển)', 3),
    (18, 'Ghi log hoạt động', 1),
]
CHECKS = {no: [] for no, _, _ in REQUIREMENTS}
METRICS = []
PW = {}


def check(item, desc, cond, detail=''):
    ok = bool(cond)
    CHECKS[item].append((desc, ok, detail))
    print(f'  [{"ĐẠT " if ok else "LỖI "}] ({item:2d}) {desc}' + (f'  <-- {detail}' if detail and not ok else ''))
    return ok


def metric(name, value):
    METRICS.append((name, value))
    print(f'  [ĐO  ] {name}: {value}')


# ---------------------------------------------------------------------------
# Client Python độc lập cho giao thức FileShare/1.0
# ---------------------------------------------------------------------------

class ProtoError(Exception):
    pass


class Client:
    def __init__(self, port, host='127.0.0.1', greet=True, timeout=60):
        self.s = socket.create_connection((host, port), timeout=timeout)
        self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.greeting = None
        if greet:
            self.greeting = self.recv_res()

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass

    def rst_close(self):
        """Đóng đột ngột: SO_LINGER = 0 khiến close() gửi RST thay vì FIN."""
        try:
            self.s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('ii', 1, 0))
        except OSError:
            pass
        self.close()

    def send_frame(self, ftype, payload=b''):
        self.s.sendall(struct.pack('!BI', ftype, len(payload)) + payload)

    def recv_exact(self, n):
        buf = bytearray(n)
        view = memoryview(buf)
        pos = 0
        while pos < n:
            r = self.s.recv_into(view[pos:], n - pos)
            if r == 0:
                raise ProtoError('server đóng kết nối')
            pos += r
        return buf

    def recv_frame(self):
        ftype, n = struct.unpack('!BI', self.recv_exact(5))
        return ftype, (self.recv_exact(n) if n else bytearray())

    def recv_res(self):
        ftype, data = self.recv_frame()
        if ftype != FT_RES:
            raise ProtoError(f'cần frame RES, nhận loại {ftype}')
        parts = data.decode('utf-8').split('\n')
        return int(parts[0]), (parts[1] if len(parts) > 1 else ''), parts[2:]

    def req(self, *fields):
        self.send_frame(FT_REQ, '\n'.join(fields).encode('utf-8'))
        return self.recv_res()

    def code(self, *fields):
        return self.req(*fields)[0]

    def upload(self, group, path, data=None, size=None, source=None, stop_at=None,
               how='abort', bad_hash=False):
        if data is not None:
            size = len(data)
            source = lambda off, n: data[off:off + n]
        code, msg, lines = self.req('UPLOAD', group, path, str(size))
        if code != 150:
            return code, msg, None, None
        offset = int(lines[0])
        h = hashlib.sha256()
        pos = 0
        while pos < offset:                       # băm phần server đã có
            n = min(MB, offset - pos)
            h.update(source(pos, n))
            pos += n
        while pos < size:
            if stop_at is not None and pos >= stop_at:
                if how == 'abort':
                    self.send_frame(FT_ABORT, b'stop')
                    code, msg, _ = self.recv_res()
                    return code, msg, offset, None
                self.rst_close()
                return None, 'rst', offset, None
            n = min(CHUNK, size - pos)
            b = source(pos, n)
            self.send_frame(FT_DATA, b)
            h.update(b)
            pos += n
        digest = '0' * 64 if bad_hash else h.hexdigest()
        self.send_frame(FT_END, digest.encode())
        code, msg, _ = self.recv_res()
        return code, msg, offset, h.hexdigest()

    def download(self, group, path, offset=0, keep=True, prefix=None, stop_after=None):
        code, msg, lines = self.req('DOWNLOAD', group, path, str(offset))
        if code != 150:
            return code, {'msg': msg}
        size = int(lines[0])
        h = hashlib.sha256()
        pos = 0
        while prefix is not None and pos < offset:
            n = min(MB, offset - pos)
            h.update(prefix(pos, n))
            pos += n
        buf = bytearray() if keep else None
        got = 0
        aborted = False
        while True:
            ftype, d = self.recv_frame()
            if ftype == FT_DATA:
                h.update(d)
                got += len(d)
                if keep:
                    buf += d
                if stop_after is not None and not aborted and got >= stop_after:
                    self.send_frame(FT_ABORT, b'stop')    # gửi ngược chiều khi đang nhận
                    aborted = True
            elif ftype == FT_END:
                return 200, {'size': size, 'got': got, 'server_hash': bytes(d).decode(),
                             'local_hash': h.hexdigest(), 'data': bytes(buf) if keep else None}
            elif ftype == FT_ABORT:
                return 499, {'size': size, 'got': got}
            else:
                raise ProtoError(f'frame loại {ftype} khi đang download')


class Pattern:
    """Nguồn dữ liệu giả ngẫu nhiên tất định, sinh theo offset (không cần lưu file lớn).
    Chu kỳ lặp là MB + 4099 byte (không chia hết các offset tròn MB) để một lỗi
    "gửi sai vị trí" khi resume không thể vô tình cho ra cùng dữ liệu."""

    def __init__(self, seed, blen=MB + 4099):
        self.b = random.Random(seed).randbytes(blen)
        self.bb = self.b + self.b

    def __call__(self, off, n):
        o = off % len(self.b)
        return self.bb[o:o + n]

    def sha256(self, size):
        h = hashlib.sha256()
        pos = 0
        while pos < size:
            n = min(MB, size - pos)
            h.update(self(pos, n))
            pos += n
        return h.hexdigest()


def is_closed(c, wait=3):
    c.s.settimeout(wait)
    try:
        return c.s.recv(1) == b''
    except (ConnectionResetError, BrokenPipeError):
        return True
    except socket.timeout:
        return False


def connect_login(port, user, pw, tries=60):
    """Đăng nhập; nếu phiên cũ chưa được dọn (409) thì thử lại."""
    last = None
    for _ in range(tries):
        c = Client(port)
        code, msg, _ = c.req('LOGIN', user, pw)
        if code == 200:
            return c
        c.close()
        last = (code, msg)
        if code != 409:
            break
        time.sleep(0.05)
    raise ProtoError(f'không đăng nhập được {user}: {last}')


def members_of(c, group):
    code, _, lines = c.req('MEMBER_LIST', group)
    return {l.split('\t')[0]: l.split('\t') for l in lines} if code == 200 else {}


def groups_of(c):
    _, _, lines = c.req('GROUP_LIST')
    return {l.split('\t')[0]: l.split('\t') for l in lines}


def names_in(c, group, path):
    code, _, lines = c.req('LIST', group, path)
    return [l.split('\t')[3] for l in lines] if code == 200 else None


def sha(b):
    return hashlib.sha256(b).hexdigest()


def sha_file(p):
    h = hashlib.sha256()
    with open(p, 'rb') as f:
        for blk in iter(lambda: f.read(MB), b''):
            h.update(blk)
    return h.hexdigest()


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    p = s.getsockname()[1]
    s.close()
    return p


def fd_count(pid):
    if os.path.isdir(f'/proc/{pid}/fd'):
        return len(os.listdir(f'/proc/{pid}/fd'))
    out = subprocess.run(['lsof', '-nP', '-p', str(pid)], capture_output=True, text=True).stdout
    return max(0, len(out.splitlines()) - 1)


def rss_kb(pid):
    out = subprocess.run(['ps', '-o', 'rss=', '-p', str(pid)], capture_output=True, text=True).stdout
    return int(out.strip() or 0)


class RssSampler(threading.Thread):
    def __init__(self, pid):
        super().__init__(daemon=True)
        self.pid, self.max, self.running = pid, 0, True

    def run(self):
        while self.running:
            self.max = max(self.max, rss_kb(self.pid))
            time.sleep(0.2)

    def stop(self):
        self.running = False
        self.join()


class Server:
    def __init__(self, datadir, extra=()):
        self.datadir, self.extra, self.p = datadir, list(extra), None
        self.port = free_port()

    def start(self):
        self.p = subprocess.Popen([SERVER_BIN, '-p', str(self.port), '-d', self.datadir, '-q', *self.extra],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        deadline = time.time() + 5
        while time.time() < deadline:
            try:
                c = Client(self.port)
                c.close()
                time.sleep(0.1)
                return
            except OSError:
                time.sleep(0.05)
        raise RuntimeError('server không khởi động được')

    def stop(self):
        if self.p and self.p.poll() is None:
            self.p.send_signal(signal.SIGINT)
            try:
                return self.p.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.p.kill()
                return -9
        return self.p.returncode if self.p else None

    def group_dir(self, name):
        with open(os.path.join(self.datadir, 'groups.db')) as f:
            for line in f:
                gid, gname = line.split('|')[:2]
                if gname == name:
                    return os.path.join(self.datadir, 'groups', gid)
        return None


# ---------------------------------------------------------------------------
# Các nhóm kiểm thử
# ---------------------------------------------------------------------------

def t_stream(S):
    I = 1
    c = Client(S.port, greet=False)
    ftype, d = c.recv_frame()
    check(I, 'Server gửi lời chào dạng frame RES ngay khi client kết nối (200 FileShare/1.0)',
          ftype == FT_RES and bytes(d).decode().startswith('200\nFileShare/1.0'), repr(bytes(d[:40])))

    frame = struct.pack('!BI', FT_REQ, 4) + b'PING'
    for b in frame:                                         # 9 lần send, mỗi lần 1 byte
        c.s.sendall(bytes([b]))
        time.sleep(0.003)
    code, msg, _ = c.recv_res()
    check(I, 'Frame bị chia nhỏ thành 9 lần send (mỗi lần 1 byte) vẫn được ghép đúng', code == 200 and msg == 'PONG')

    c.s.sendall(frame * 3)                                  # 3 frame trong 1 lần send
    rs = [c.recv_res() for _ in range(3)]
    check(I, '3 frame gộp chung một lần send được tách đúng thành 3 yêu cầu/3 phản hồi',
          all(r[0] == 200 and r[1] == 'PONG' for r in rs))

    t = []
    for _ in range(300):
        t0 = time.perf_counter()
        c.req('PING')
        t.append(time.perf_counter() - t0)
    avg = sum(t) / len(t) * 1000
    metric('Độ trễ khứ hồi PING trung bình (loopback, 300 lần)', f'{avg:.3f} ms')
    check(I, f'Độ trễ yêu cầu/phản hồi thấp nhờ TCP_NODELAY + gửi header & payload bằng 1 lần sendmsg ({avg:.3f} ms)',
          avg < 5)

    code, _, _ = c.req('HELLO_WORLD')
    check(I, 'Lệnh không xác định trả 400 nhưng kết nối vẫn dùng tiếp được', code == 400 and c.code('PING') == 200)
    c.close()

    # Phản hồi lớn hơn 64 KiB: bên nhận phải gọi recv nhiều lần cho một frame
    u = connect_login_new(S.port, 'streamer', 'stream123')
    u.code('GROUP_CREATE', 'StreamTest')
    n = 1500
    for i in range(n):
        u.code('MKDIR', 'StreamTest', f'thu_muc_kiem_tra_phan_hoi_kich_thuoc_lon_{i:05d}')
    u.send_frame(FT_REQ, b'LIST\nStreamTest\n')
    ftype, d = u.recv_frame()
    lines = bytes(d).decode().split('\n')[2:]
    check(I, f'Phản hồi {len(d) // 1024} KiB (> 64 KiB, cần nhiều lần recv) được nhận trọn vẹn: đủ {n} dòng',
          len(d) > 65536 and len(lines) == n)
    u.close()

    c2 = Client(S.port)
    c2.s.sendall(struct.pack('!BI', FT_REQ, 0x7FFFFFFF))
    code, _, _ = c2.recv_res()
    check(I, 'Frame khai báo Length = 2 GiB bị từ chối (413) và đóng kết nối, không cấp phát bộ nhớ',
          code == 413 and is_closed(c2))
    c3 = Client(S.port)
    c3.s.sendall(struct.pack('!BI', 9, 4) + b'PING')
    code, _, _ = c3.recv_res()
    check(I, 'Frame có Type không hợp lệ bị từ chối (400) và đóng kết nối', code == 400 and is_closed(c3))
    c4 = Client(S.port)
    c4.send_frame(FT_DATA, b'abc')
    code, _, _ = c4.recv_res()
    check(I, 'Frame DATA gửi ngoài phiên truyền file bị coi là sai giao thức (400)', code == 400 and is_closed(c4))


def connect_login_new(port, user, pw):
    c = Client(port)
    c.code('REGISTER', user, pw)
    c.code('LOGIN', user, pw)
    return c


def t_accounts(S):
    I = 3
    c = Client(S.port)
    check(I, 'Đăng ký tài khoản mới hợp lệ', c.code('REGISTER', 'alice', 'alice123') == 200)
    PW['alice'] = 'alice123'
    ok = True
    for u in ['bob', 'carol', 'dave', 'eve', 'frank', 'gina', 'mallory']:
        PW[u] = u + '_pw1'
        ok &= c.code('REGISTER', u, PW[u]) == 200
    check(I, 'Đăng ký thêm 7 tài khoản khác', ok)
    check(I, 'Đăng ký trùng tên bị từ chối (409)', c.code('REGISTER', 'alice', 'other123') == 409)
    check(I, 'Tên tài khoản không hợp lệ ("a", "ten co dau cach!") bị từ chối (400)',
          c.code('REGISTER', 'a', 'xxxx') == 400 and c.code('REGISTER', 'ten co dau cach!', 'xxxx') == 400)
    check(I, 'Mật khẩu quá ngắn bị từ chối (400)', c.code('REGISTER', 'shortpw', '12') == 400)
    db = open(os.path.join(S.datadir, 'users.db')).read()
    check(I, 'Mật khẩu không lưu dạng rõ: users.db chỉ chứa salt (16 byte) + SHA-256 (32 byte)',
          'alice123' not in db and re.search(r'^alice\|[0-9a-f]{32}\|[0-9a-f]{64}\|\d+$', db, re.M))
    c.close()

    a = connect_login(S.port, 'alice', 'alice123')
    check(I, 'Đổi mật khẩu khi nhập sai mật khẩu cũ bị từ chối (401)', a.code('PASSWD', 'sai_mk', 'alice456') == 401)
    check(I, 'Đổi mật khẩu thành công', a.code('PASSWD', 'alice123', 'alice456') == 200)
    PW['alice'] = 'alice456'
    a.code('LOGOUT')
    check(I, 'Sau khi đổi: mật khẩu cũ không đăng nhập được, mật khẩu mới thì được',
          a.code('LOGIN', 'alice', 'alice123') == 401 and a.code('LOGIN', 'alice', 'alice456') == 200)
    a.close()


def t_sessions(S):
    I = 4
    c = Client(S.port)
    check(I, 'Chưa đăng nhập thì không dùng được chức năng (401)',
          c.code('GROUP_LIST') == 401 and c.code('LIST', 'x', '') == 401)
    check(I, 'Sai mật khẩu bị từ chối (401)', c.code('LOGIN', 'bob', 'sai') == 401)
    code, _, lines = c.req('LOGIN', 'bob', PW['bob'])
    check(I, 'Đăng nhập đúng trả 200 kèm mã phiên ngẫu nhiên 64 bit',
          code == 200 and lines and re.fullmatch('[0-9a-f]{16}', lines[0]))
    code, _, lines = c.req('WHOAMI')
    info = dict(l.split('\t', 1) for l in lines)
    check(I, 'WHOAMI trả đúng tài khoản, mã phiên, địa chỉ IP:port của client',
          info.get('user') == 'bob' and re.fullmatch(r'127\.0\.0\.1:\d+', info.get('address', '')))
    c2 = Client(S.port)
    check(I, 'Đăng nhập trùng tài khoản từ kết nối khác bị từ chối (409)', c2.code('LOGIN', 'bob', PW['bob']) == 409)
    check(I, 'Đăng nhập lần 2 trên cùng kết nối bị từ chối (409)', c.code('LOGIN', 'bob', PW['bob']) == 409)
    check(I, 'LOGOUT hủy phiên: lệnh sau đó bị 401', c.code('LOGOUT') == 200 and c.code('GROUP_LIST') == 401)
    check(I, 'Sau LOGOUT, tài khoản đăng nhập lại được từ kết nối khác', c2.code('LOGIN', 'bob', PW['bob']) == 200)
    c2.close()
    t0, ok = time.time(), False
    while time.time() - t0 < 3:
        if c.code('LOGIN', 'bob', PW['bob']) == 200:
            ok = True
            break
        time.sleep(0.02)
    check(I, f'Client ngắt kết nối -> server tự hủy phiên (đăng nhập lại được sau {time.time() - t0:.2f}s)', ok)
    c.close()
    m = Client(S.port)
    codes = [m.code('LOGIN', 'mallory', 'sai_mk') for _ in range(5)]
    code6 = m.code('LOGIN', 'mallory', PW['mallory'])
    check(I, 'Sai mật khẩu 5 lần liên tiếp -> tài khoản bị tạm khóa (423) kể cả khi nhập đúng',
          codes == [401] * 5 and code6 == 423, f'{codes} {code6}')
    m.close()


def t_group_create(S, U):
    I, A = 6, U['alice']
    check(I, 'Tạo nhóm mới thành công', A.code('GROUP_CREATE', 'DoAn') == 200)
    check(I, 'Tên nhóm trùng bị từ chối (409)', A.code('GROUP_CREATE', 'DoAn') == 409)
    check(I, 'Tên nhóm không hợp lệ bị từ chối (400)', A.code('GROUP_CREATE', 'ten nhom/xau') == 400)
    check(I, 'Người tạo nhóm là trưởng nhóm', members_of(A, 'DoAn').get('alice', [None, None])[1] == 'leader')
    gd = S.group_dir('DoAn')
    check(I, 'Mỗi nhóm có thư mục riêng trên server (server_data/groups/<id>)', gd and os.path.isdir(gd))
    check(I, 'Người tạo truy cập được ngay thư mục của nhóm (rỗng)', A.req('LIST', 'DoAn', '')[0:3:2] == (200, []))


def t_join(S, U):
    I, A, B, D = 9, U['alice'], U['bob'], U['dave']
    check(I, 'Gửi yêu cầu tham gia nhóm', B.code('JOIN_REQUEST', 'DoAn') == 200)
    check(I, 'Gửi trùng yêu cầu bị từ chối (409)', B.code('JOIN_REQUEST', 'DoAn') == 409)
    check(I, 'Xin vào nhóm không tồn tại -> 404', B.code('JOIN_REQUEST', 'KhongCo') == 404)
    check(I, 'Đang chờ duyệt thì chưa truy cập được thư mục nhóm (403)', B.code('LIST', 'DoAn', '') == 403)
    code, _, lines = A.req('REQUEST_LIST', 'DoAn')
    check(I, 'Trưởng nhóm xem được danh sách yêu cầu đang chờ', code == 200 and any(l.startswith('bob\t') for l in lines))
    check(I, 'Trưởng nhóm phê duyệt yêu cầu', A.code('REQUEST_APPROVE', 'DoAn', 'bob') == 200)
    check(I, 'Sau khi được duyệt: trở thành thành viên, truy cập được thư mục nhóm',
          B.code('LIST', 'DoAn', '') == 200 and 'bob' in members_of(A, 'DoAn'))
    D.code('JOIN_REQUEST', 'DoAn')
    check(I, 'Trưởng nhóm từ chối yêu cầu', A.code('REQUEST_REJECT', 'DoAn', 'dave') == 200)
    check(I, 'Bị từ chối thì không trở thành thành viên (403)',
          D.code('LIST', 'DoAn', '') == 403 and 'dave' not in members_of(A, 'DoAn'))
    check(I, 'Duyệt một yêu cầu không tồn tại -> 404', A.code('REQUEST_APPROVE', 'DoAn', 'dave') == 404)
    check(I, 'Đã là thành viên thì không xin vào lại được (409)', B.code('JOIN_REQUEST', 'DoAn') == 409)
    check(I, 'Thành viên thường không được xem/phê duyệt yêu cầu (403)',
          B.code('REQUEST_LIST', 'DoAn') == 403 and B.code('REQUEST_APPROVE', 'DoAn', 'dave') == 403)


def t_invite(S, U):
    I, A, B, C, E = 10, U['alice'], U['bob'], U['carol'], U['eve']
    check(I, 'Trưởng nhóm gửi lời mời', A.code('INVITE', 'DoAn', 'carol') == 200)
    check(I, 'Mời trùng bị từ chối (409)', A.code('INVITE', 'DoAn', 'carol') == 409)
    code, _, lines = C.req('INVITE_LIST')
    check(I, 'Người được mời thấy lời mời (tên nhóm + người mời)',
          code == 200 and any(l.split('\t')[:2] == ['DoAn', 'alice'] for l in lines))
    check(I, 'Chưa đồng ý thì chưa truy cập được (403)', C.code('LIST', 'DoAn', '') == 403)
    check(I, 'Người được mời đồng ý -> trở thành thành viên',
          C.code('INVITE_ACCEPT', 'DoAn') == 200 and C.code('LIST', 'DoAn', '') == 200)
    A.code('INVITE', 'DoAn', 'eve')
    check(I, 'Người được mời từ chối -> không trở thành thành viên',
          E.code('INVITE_DECLINE', 'DoAn') == 200 and E.code('LIST', 'DoAn', '') == 403)
    check(I, 'Đồng ý một lời mời không tồn tại -> 404', E.code('INVITE_ACCEPT', 'DoAn') == 404)
    check(I, 'Mời người dùng không tồn tại -> 404', A.code('INVITE', 'DoAn', 'khong_ton_tai') == 404)
    check(I, 'Mời người đã là thành viên -> 409', A.code('INVITE', 'DoAn', 'bob') == 409)
    check(I, 'Thành viên thường không được mời người khác (403)', B.code('INVITE', 'DoAn', 'eve') == 403)
    for u in ['frank', 'gina']:
        A.code('INVITE', 'DoAn', u)
        U[u].code('INVITE_ACCEPT', 'DoAn')


def t_group_list(S, U):
    I, A, B, D = 7, U['alice'], U['bob'], U['dave']
    D.code('GROUP_CREATE', 'NhomDave')
    A.code('GROUP_CREATE', 'NhomPhu')
    rows = groups_of(B)
    check(I, 'Liệt kê được tất cả các nhóm trên hệ thống', {'DoAn', 'NhomDave', 'NhomPhu'} <= rows.keys())
    n = len(members_of(A, 'DoAn'))
    check(I, 'Mỗi nhóm có tên trưởng nhóm và số thành viên chính xác',
          rows['DoAn'][1] == 'alice' and rows['DoAn'][2] == str(n) and rows['NhomDave'][1] == 'dave')
    check(I, 'Hiển thị vai trò của người xem với từng nhóm (member / none)',
          rows['DoAn'][3] == 'member' and rows['NhomDave'][3] == 'none')
    B.code('JOIN_REQUEST', 'NhomDave')
    D.code('INVITE', 'NhomDave', 'alice')
    ra, rb = groups_of(A), groups_of(B)
    check(I, 'Trạng thái "đã xin vào" / "được mời" / "trưởng nhóm" được cập nhật đúng',
          rb['NhomDave'][3] == 'requested' and ra['NhomDave'][3] == 'invited' and ra['DoAn'][3] == 'leader')


def t_member_list(S, U):
    I, A, B, D, F = 8, U['alice'], U['bob'], U['dave'], U['frank']
    F.code('LOGOUT')
    code, _, lines = B.req('MEMBER_LIST', 'DoAn')
    rows = {l.split('\t')[0]: l.split('\t') for l in lines}
    check(I, 'Liệt kê đầy đủ thành viên của nhóm', set(rows) == {'alice', 'bob', 'carol', 'frank', 'gina'}, str(rows.keys()))
    check(I, 'Phân biệt trưởng nhóm / thành viên; trưởng nhóm đứng đầu danh sách',
          lines and lines[0].startswith('alice\tleader') and rows['bob'][1] == 'member')
    check(I, 'Có thời điểm tham gia và trạng thái online/offline theo phiên đăng nhập',
          rows['bob'][3] == '1' and rows['frank'][3] == '0' and int(rows['bob'][2]) > 0)
    U['frank'] = connect_login(S.port, 'frank', PW['frank'])
    check(I, 'Người ngoài nhóm không xem được danh sách thành viên (403)', D.code('MEMBER_LIST', 'DoAn') == 403)
    check(I, 'Nhóm không tồn tại -> 404', B.code('MEMBER_LIST', 'KhongCo') == 404)


def t_list(S, U):
    I, A, B = 13, U['alice'], U['bob']
    A.code('MKDIR', 'DoAn', 'TaiLieu')
    A.code('MKDIR', 'DoAn', 'BaoCao')
    A.upload('DoAn', 'readme.txt', b'Hello FileShare\n')
    slide = os.urandom(12345)
    A.upload('DoAn', 'TaiLieu/slide.pdf', slide)
    code, _, lines = B.req('LIST', 'DoAn', '')
    e = [l.split('\t') for l in lines]
    check(I, 'Thành viên liệt kê được thư mục gốc của nhóm', code == 200 and {x[3] for x in e} == {'TaiLieu', 'BaoCao', 'readme.txt'})
    check(I, 'Phân biệt thư mục (D) / file (F); thư mục xếp trước, sắp theo tên',
          [(x[0], x[3]) for x in e] == [('D', 'BaoCao'), ('D', 'TaiLieu'), ('F', 'readme.txt')])
    rd = [x for x in e if x[3] == 'readme.txt'][0]
    check(I, 'Hiển thị đúng kích thước và thời gian sửa đổi', rd[1] == '16' and abs(int(rd[2]) - time.time()) < 300)
    code, _, lines = B.req('LIST', 'DoAn', 'TaiLieu')
    check(I, 'Liệt kê thư mục con', code == 200 and lines == [f'F\t12345\t{lines[0].split(chr(9))[2]}\tslide.pdf'])
    check(I, 'Đường dẫn được chuẩn hóa ("/TaiLieu/", "TaiLieu//")',
          B.code('LIST', 'DoAn', '/TaiLieu/') == 200 and B.code('LIST', 'DoAn', 'TaiLieu//') == 200)
    check(I, 'Thư mục không tồn tại -> 404', B.code('LIST', 'DoAn', 'KhongCo') == 404)
    check(I, 'LIST trên một file -> 400', B.code('LIST', 'DoAn', 'readme.txt') == 400)
    check(I, 'Thư mục rỗng trả danh sách rỗng', B.req('LIST', 'DoAn', 'BaoCao')[2] == [])


def t_updown(S, U):
    I, A, B, G = 14, U['alice'], U['bob'], U['gina']
    text = 'Xin chào, đây là file văn bản tiếng Việt.\n'.encode() * 100
    code, msg, _, _ = B.upload('DoAn', 'BaoCao/ghi_chu.txt', text)
    check(I, 'Thành viên upload file văn bản', code == 200, msg)
    code, info = A.download('DoAn', 'BaoCao/ghi_chu.txt')
    check(I, 'Download lại đúng từng byte, SHA-256 khớp',
          code == 200 and info['data'] == text and info['server_hash'] == sha(text))
    rnd = os.urandom(5 * MB)
    code, msg, _, _ = B.upload('DoAn', 'BaoCao/du_lieu.bin', rnd)
    stored = os.path.join(S.group_dir('DoAn'), 'BaoCao', 'du_lieu.bin')
    check(I, 'File nhị phân 5 MB lưu trên server giống hệt bản gốc', code == 200 and sha_file(stored) == sha(rnd))
    code, info = U['carol'].download('DoAn', 'BaoCao/du_lieu.bin')
    check(I, 'Thành viên khác download file 5 MB, dữ liệu giống hệt', code == 200 and info['data'] == rnd)
    code, _, _, _ = B.upload('DoAn', 'BaoCao/rong.txt', b'')
    code2, info = A.download('DoAn', 'BaoCao/rong.txt')
    check(I, 'File rỗng (0 byte) upload/download được', code == 200 and code2 == 200 and info['data'] == b'')
    vn = 'Báo cáo cuối kỳ (bản 2).txt'
    code, _, _, _ = B.upload('DoAn', 'BaoCao/' + vn, 'Nội dung có dấu'.encode())
    code2, info = A.download('DoAn', 'BaoCao/' + vn)
    check(I, 'Tên file tiếng Việt có dấu, khoảng trắng, ngoặc (UTF-8)',
          code == 200 and vn in names_in(A, 'DoAn', 'BaoCao') and info['data'] == 'Nội dung có dấu'.encode())
    check(I, 'Upload trùng tên file đã có bị từ chối (409) - không ghi đè dữ liệu của người khác',
          B.upload('DoAn', 'BaoCao/ghi_chu.txt', b'x')[0] == 409)
    check(I, 'Upload vào thư mục không tồn tại -> 404', B.upload('DoAn', 'KhongCo/a.txt', b'x')[0] == 404)
    check(I, 'Download file không tồn tại -> 404; download một thư mục -> 400',
          A.req('DOWNLOAD', 'DoAn', 'khong_co.txt', '0')[0] == 404 and A.req('DOWNLOAD', 'DoAn', 'BaoCao', '0')[0] == 400)
    code, _, _, _ = B.upload('DoAn', 'BaoCao/sai_hash.bin', b'abc' * 1000, bad_hash=True)
    check(I, 'Checksum SHA-256 sai ở cuối phiên upload -> 422 và file KHÔNG được lưu',
          code == 422 and A.req('DOWNLOAD', 'DoAn', 'BaoCao/sai_hash.bin', '0')[0] == 404)
    code, _, _ = G.req('UPLOAD', 'DoAn', 'BaoCao/qua_kich_thuoc.bin', '10')
    G.send_frame(FT_DATA, b'x' * 20)
    code2, _, _ = G.recv_res()
    check(I, 'Gửi nhiều dữ liệu hơn kích thước khai báo -> 400, đóng kết nối, không lưu file',
          code == 150 and code2 == 400 and is_closed(G) and A.req('DOWNLOAD', 'DoAn', 'BaoCao/qua_kich_thuoc.bin', '0')[0] == 404)
    U['gina'] = connect_login(S.port, 'gina', PW['gina'])


def t_big(S, U, big_mb):
    I, A, B = 15, U['alice'], U['bob']
    size = big_mb * MB
    pat = Pattern(1)
    sampler = RssSampler(S.p.pid)
    base_rss = rss_kb(S.p.pid)
    sampler.start()
    t0 = time.time()
    code, msg, _, h_up = B.upload('DoAn', 'BaoCao/file_lon.bin', size=size, source=pat)
    dt = time.time() - t0
    sampler.stop()
    check(I, f'Upload file {big_mb} MB theo từng khối 64 KiB, SHA-256 hai đầu khớp', code == 200, f'{code} {msg}')
    metric(f'Upload {big_mb} MB (loopback, gồm tính SHA-256)', f'{dt:.2f} s, {size / MB / dt:.0f} MB/s')
    metric('RSS server trước / tối đa trong lúc upload file lớn', f'{base_rss / 1024:.1f} MB / {sampler.max / 1024:.1f} MB')
    check(I, f'Bộ nhớ server không phụ thuộc kích thước file (RSS tối đa {sampler.max / 1024:.1f} MB < 64 MB)',
          0 < sampler.max < 64 * 1024)
    t0 = time.time()
    code, info = A.download('DoAn', 'BaoCao/file_lon.bin', keep=False)
    dt = time.time() - t0
    check(I, f'Download file {big_mb} MB, SHA-256 khớp với bản gốc',
          code == 200 and info['got'] == size and info['server_hash'] == info['local_hash'] == h_up)
    metric(f'Download {big_mb} MB (loopback, gồm tính SHA-256)', f'{dt:.2f} s, {size / MB / dt:.0f} MB/s')

    size2, pat2 = 64 * MB, Pattern(2)
    code, msg, _, _ = B.upload('DoAn', 'BaoCao/resume.bin', size=size2, source=pat2, stop_at=20 * MB, how='abort')
    check(I, 'Tạm dừng upload (gửi ABORT) -> server trả 499 và giữ lại 20 MB đã nhận', code == 499, f'{code} {msg}')
    code, msg, off, h = B.upload('DoAn', 'BaoCao/resume.bin', size=size2, source=pat2)
    check(I, 'Upload lại -> server báo offset = 20 MB, chỉ gửi phần còn lại; SHA-256 toàn file khớp',
          code == 200 and off == 20 * MB and h == pat2.sha256(size2), f'{code} {msg} offset={off}')

    G = U['gina']
    pat3 = Pattern(3)
    G.upload('DoAn', 'BaoCao/resume2.bin', size=size2, source=pat3, stop_at=30 * MB, how='rst')
    code = off = None
    for _ in range(100):                                   # chờ server phát hiện mất kết nối
        G = connect_login(S.port, 'gina', PW['gina'])
        code, msg, off, h = G.upload('DoAn', 'BaoCao/resume2.bin', size=size2, source=pat3)
        if code != 409:
            break
        G.close()
        time.sleep(0.05)
    U['gina'] = G
    stored = os.path.join(S.group_dir('DoAn'), 'BaoCao', 'resume2.bin')
    check(I, f'Mất kết nối đột ngột (RST) ở 30 MB -> kết nối lại, tiếp tục từ offset {(off or 0) / MB:.1f} MB, file toàn vẹn',
          code == 200 and off and off > 0 and sha_file(stored) == pat3.sha256(size2), f'{code} offset={off}')

    code, info = A.download('DoAn', 'BaoCao/resume.bin', offset=10 * MB, keep=False, prefix=pat2)
    check(I, 'Download tiếp từ offset 10 MB: chỉ nhận phần còn lại, SHA-256 toàn file khớp',
          code == 200 and info['got'] == size2 - 10 * MB and info['server_hash'] == info['local_hash'] == pat2.sha256(size2))
    code, info = A.download('DoAn', 'BaoCao/resume.bin', keep=False, stop_after=5 * MB)
    check(I, 'Tạm dừng download: client gửi ABORT ngược chiều khi đang nhận (TCP song công) -> server dừng, kết nối dùng tiếp được',
          code == 499 and info['got'] < size2 and A.code('PING') == 200, f'{code} {info}')

    huge = 5 * 1024 * MB
    code, msg, _, _ = B.upload('DoAn', 'BaoCao/huge.bin', size=huge, source=pat, stop_at=8 * MB, how='abort')
    code2, _, lines = B.req('UPLOAD', 'DoAn', 'BaoCao/huge.bin', str(huge))
    off = int(lines[0]) if code2 == 150 else None
    if code2 == 150:
        B.send_frame(FT_ABORT, b'stop')
        B.recv_res()
    check(I, 'Kích thước > 4 GiB (khai báo 5 GiB) được xử lý bằng số nguyên 64 bit: nhận, tạm dừng, resume đúng offset 8 MB',
          code == 499 and code2 == 150 and off == 8 * MB, f'{code} {code2} {off}')
    check(I, 'Khai báo kích thước vượt dung lượng đĩa trống -> 507 ngay từ đầu (không nhận dữ liệu thừa)',
          B.req('UPLOAD', 'DoAn', 'BaoCao/qua_lon.bin', str(2 ** 60))[0] == 507)


def t_fileops(S, U):
    I, A, B = 16, U['alice'], U['bob']
    B.upload('DoAn', 'BaoCao/a.txt', b'noi dung A')
    check(I, 'Trưởng nhóm đổi tên file',
          A.code('RENAME', 'DoAn', 'BaoCao/a.txt', 'b.txt') == 200 and
          'b.txt' in names_in(A, 'DoAn', 'BaoCao') and 'a.txt' not in names_in(A, 'DoAn', 'BaoCao'))
    check(I, 'Đổi tên trùng file đã có -> 409; tên mới chứa "/" -> 400',
          A.code('RENAME', 'DoAn', 'BaoCao/b.txt', 'ghi_chu.txt') == 409 and A.code('RENAME', 'DoAn', 'BaoCao/b.txt', 'x/y') == 400)
    check(I, 'Thành viên sao chép file sang đường dẫn mới, nội dung giống hệt',
          B.code('COPY', 'DoAn', 'BaoCao/b.txt', 'TaiLieu/b_copy.txt') == 200 and
          A.download('DoAn', 'TaiLieu/b_copy.txt')[1].get('data') == b'noi dung A' and
          'b.txt' in names_in(A, 'DoAn', 'BaoCao'))
    check(I, 'Sao chép vào một thư mục giữ nguyên tên file (giống lệnh cp)',
          B.code('COPY', 'DoAn', 'BaoCao/b.txt', 'TaiLieu') == 200 and 'b.txt' in names_in(A, 'DoAn', 'TaiLieu'))
    check(I, 'Trưởng nhóm di chuyển file sang thư mục khác',
          A.code('MOVE', 'DoAn', 'TaiLieu/b_copy.txt', 'BaoCao/moved.txt') == 200 and
          'moved.txt' in names_in(A, 'DoAn', 'BaoCao') and 'b_copy.txt' not in names_in(A, 'DoAn', 'TaiLieu'))
    check(I, 'Trưởng nhóm xóa file', A.code('DELETE', 'DoAn', 'BaoCao/moved.txt') == 200 and
          A.req('DOWNLOAD', 'DoAn', 'BaoCao/moved.txt', '0')[0] == 404)
    check(I, 'Thành viên thường không được đổi tên / xóa / di chuyển file (403)',
          B.code('RENAME', 'DoAn', 'BaoCao/b.txt', 'z.txt') == 403 and B.code('DELETE', 'DoAn', 'BaoCao/b.txt') == 403 and
          B.code('MOVE', 'DoAn', 'BaoCao/b.txt', 'TaiLieu/z.txt') == 403)
    check(I, 'Đích đã tồn tại -> 409; nguồn không tồn tại -> 404',
          A.code('MOVE', 'DoAn', 'BaoCao/b.txt', 'TaiLieu') == 409 and A.code('COPY', 'DoAn', 'khong.txt', 'x') == 404)


def walk(c, group, path):
    out = {}
    _, _, lines = c.req('LIST', group, path)
    for l in lines:
        t, size, _, name = l.split('\t')
        p = f'{path}/{name}' if path else name
        out[p[len(path):]] = t
        if t == 'D':
            for k, v in walk(c, group, p).items():
                out[p[len(path):] + k] = v
        else:
            out[p[len(path):]] = sha(c.download(group, p)[1]['data'])
    return out


def t_dirops(S, U):
    I, A, B = 17, U['alice'], U['bob']
    check(I, 'Thành viên tạo thư mục', B.code('MKDIR', 'DoAn', 'DuAn') == 200)
    check(I, 'Tạo thư mục lồng nhau nhiều cấp',
          B.code('MKDIR', 'DoAn', 'DuAn/src') == 200 and B.code('MKDIR', 'DoAn', 'DuAn/src/net') == 200)
    check(I, 'Thư mục đã tồn tại -> 409; thư mục cha không tồn tại -> 404',
          B.code('MKDIR', 'DoAn', 'DuAn') == 409 and B.code('MKDIR', 'DoAn', 'X/Y') == 404)
    B.upload('DoAn', 'DuAn/README.md', b'# Du an\n')
    B.upload('DoAn', 'DuAn/src/net/server.c', os.urandom(100_000))
    B.upload('DoAn', 'DuAn/src/main.c', os.urandom(3000))
    before = walk(A, 'DoAn', 'DuAn')
    check(I, 'Trưởng nhóm đổi tên thư mục (giữ nguyên nội dung bên trong)',
          A.code('RENAME', 'DoAn', 'DuAn', 'DuAn_v1') == 200 and walk(A, 'DoAn', 'DuAn_v1') == before)
    check(I, 'Thành viên sao chép thư mục ĐỆ QUY: toàn bộ cây thư mục và nội dung file giống hệt',
          B.code('COPY', 'DoAn', 'DuAn_v1', 'DuAn_v2') == 200 and walk(A, 'DoAn', 'DuAn_v2') == before)
    check(I, 'Trưởng nhóm di chuyển thư mục vào thư mục khác',
          A.code('MOVE', 'DoAn', 'DuAn_v2', 'TaiLieu') == 200 and 'DuAn_v2' in names_in(A, 'DoAn', 'TaiLieu') and
          'DuAn_v2' not in names_in(A, 'DoAn', '') and walk(A, 'DoAn', 'TaiLieu/DuAn_v2') == before)
    check(I, 'Không thể di chuyển / sao chép thư mục vào chính nó (400)',
          A.code('MOVE', 'DoAn', 'DuAn_v1', 'DuAn_v1/src') == 400 and B.code('COPY', 'DoAn', 'DuAn_v1', 'DuAn_v1/src/net') == 400)
    disk = os.path.join(S.group_dir('DoAn'), 'TaiLieu', 'DuAn_v2')
    check(I, 'Trưởng nhóm xóa thư mục không rỗng (xóa đệ quy)',
          A.code('DELETE', 'DoAn', 'TaiLieu/DuAn_v2') == 200 and A.code('LIST', 'DoAn', 'TaiLieu/DuAn_v2') == 404 and
          not os.path.exists(disk))
    check(I, 'Thành viên thường không được đổi tên / xóa / di chuyển thư mục (403)',
          B.code('RENAME', 'DoAn', 'DuAn_v1', 'X') == 403 and B.code('DELETE', 'DoAn', 'DuAn_v1') == 403 and
          B.code('MOVE', 'DoAn', 'DuAn_v1', 'TaiLieu') == 403)
    check(I, 'Không thể xóa / đổi tên thư mục gốc của nhóm (400)',
          A.code('DELETE', 'DoAn', '') == 400 and A.code('DELETE', 'DoAn', '/') == 400 and
          A.code('RENAME', 'DoAn', '/', 'x') == 400)


def t_access(S, U):
    I, A, B, D = 5, U['alice'], U['bob'], U['dave']
    codes = [D.code('LIST', 'DoAn', ''), D.req('DOWNLOAD', 'DoAn', 'readme.txt', '0')[0],
             D.req('UPLOAD', 'DoAn', 'x.txt', '1')[0], D.code('MKDIR', 'DoAn', 'x'), D.code('MEMBER_LIST', 'DoAn'),
             D.code('COPY', 'DoAn', 'readme.txt', 'r2.txt')]
    check(I, 'Người ngoài nhóm: LIST / DOWNLOAD / UPLOAD / MKDIR / MEMBER_LIST / COPY đều bị 403', codes == [403] * 6, str(codes))
    okm = (B.code('LIST', 'DoAn', '') == 200 and B.code('MKDIR', 'DoAn', 'ThanhVienTao') == 200 and
           B.upload('DoAn', 'ThanhVienTao/f.txt', b'f')[0] == 200 and B.download('DoAn', 'readme.txt')[0] == 200 and
           B.code('COPY', 'DoAn', 'readme.txt', 'ThanhVienTao') == 200)
    check(I, 'Thành viên được phép: LIST, MKDIR, UPLOAD, DOWNLOAD, COPY', okm)
    codes = [B.code('DELETE', 'DoAn', 'readme.txt'), B.code('RENAME', 'DoAn', 'readme.txt', 'r.txt'),
             B.code('MOVE', 'DoAn', 'readme.txt', 'TaiLieu')]
    check(I, 'Thành viên KHÔNG được: DELETE / RENAME / MOVE (403) - chỉ trưởng nhóm', codes == [403] * 3, str(codes))
    codes = [B.code('REQUEST_LIST', 'DoAn'), B.code('REQUEST_APPROVE', 'DoAn', 'x'), B.code('INVITE', 'DoAn', 'dave'),
             B.code('KICK', 'DoAn', 'carol')]
    check(I, 'Thành viên KHÔNG được quản lý nhóm: xem/duyệt yêu cầu, mời, xóa thành viên (403)', codes == [403] * 4, str(codes))
    codes = [B.code('LIST', 'DoAn', '..'), B.code('LIST', 'DoAn', '../..'), B.req('DOWNLOAD', 'DoAn', '../../users.db', '0')[0],
             B.req('DOWNLOAD', 'DoAn', 'TaiLieu/../../../users.db', '0')[0], B.code('MKDIR', 'DoAn', '.an'),
             B.req('UPLOAD', 'DoAn', 'a\\..\\b', '1')[0], B.code('LIST', 'DoAn', 'Tai\x01Lieu')]
    check(I, 'Chặn path traversal: "..", "../..", tên ẩn, "\\", ký tự điều khiển (400)', codes == [400] * 7, str(codes))
    check(I, 'Thành viên nhóm này không truy cập được nhóm khác (403)', B.code('LIST', 'NhomPhu', '') == 403)
    fresh = Client(S.port)
    check(I, 'Kết nối chưa đăng nhập không truy cập được file (401)',
          fresh.code('LIST', 'DoAn', '') == 401 and fresh.req('DOWNLOAD', 'DoAn', 'readme.txt', '0')[0] == 401)
    fresh.close()


def t_kick(S, U):
    I, A, B, F = 12, U['alice'], U['bob'], U['frank']
    check(I, 'Trưởng nhóm xóa thành viên khỏi nhóm',
          A.code('KICK', 'DoAn', 'frank') == 200 and 'frank' not in members_of(A, 'DoAn'))
    check(I, 'Thành viên bị xóa mất quyền truy cập NGAY LẬP TỨC dù vẫn đang đăng nhập (403)',
          F.code('LIST', 'DoAn', '') == 403 and F.req('DOWNLOAD', 'DoAn', 'readme.txt', '0')[0] == 403)
    check(I, 'Không thể tự xóa chính mình (400)', A.code('KICK', 'DoAn', 'alice') == 400)
    check(I, 'Xóa người không phải thành viên -> 404', A.code('KICK', 'DoAn', 'dave') == 404)
    check(I, 'Thành viên thường không được xóa người khác (403)', B.code('KICK', 'DoAn', 'carol') == 403)


def t_leave(S, U):
    I, A, B, C, D = 11, U['alice'], U['bob'], U['carol'], U['dave']
    check(I, 'Thành viên rời nhóm -> không còn trong danh sách, mất quyền truy cập',
          C.code('LEAVE', 'DoAn') == 200 and 'carol' not in members_of(A, 'DoAn') and C.code('LIST', 'DoAn', '') == 403)
    check(I, 'Người ngoài nhóm không thể rời nhóm (403)', D.code('LEAVE', 'DoAn') == 403)
    check(I, 'Trưởng nhóm là thành viên duy nhất -> không được rời (409)', D.code('LEAVE', 'NhomDave') == 409)
    A.code('GROUP_CREATE', 'ChuyenGiao')
    A.code('INVITE', 'ChuyenGiao', 'bob')
    B.code('INVITE_ACCEPT', 'ChuyenGiao')
    A.code('INVITE', 'ChuyenGiao', 'carol')
    C.code('INVITE_ACCEPT', 'ChuyenGiao')
    check(I, 'Trưởng nhóm rời nhóm -> quyền trưởng nhóm chuyển cho thành viên tham gia sớm nhất',
          A.code('LEAVE', 'ChuyenGiao') == 200 and groups_of(B)['ChuyenGiao'][1] == 'bob' and
          'alice' not in members_of(B, 'ChuyenGiao'))
    check(I, 'Trưởng nhóm mới có đầy đủ quyền quản trị (xóa file, xóa thành viên)',
          B.upload('ChuyenGiao', 'x.txt', b'x')[0] == 200 and B.code('DELETE', 'ChuyenGiao', 'x.txt') == 200 and
          B.code('KICK', 'ChuyenGiao', 'carol') == 200)


def t_cclient(S):
    tmp = os.path.join(WORK, 'cclient')
    os.makedirs(tmp, exist_ok=True)
    data = os.urandom(3 * MB + 123)
    with open(os.path.join(tmp, 'input.bin'), 'wb') as f:
        f.write(data)
    os.makedirs(os.path.join(tmp, 'tai_ve'), exist_ok=True)
    script = ('register cliuser clipass1\nlogin cliuser clipass1\ncreate CliGroup\nuse CliGroup\n'
              'mkdir thu_muc\nput input.bin thu_muc/du_lieu.bin\nput input.bin thu_muc/\nls thu_muc\n'
              'get thu_muc/du_lieu.bin output.bin\nget thu_muc/input.bin tai_ve\n'
              'cd thu_muc\npwd\ncd ..\ncp thu_muc ban_sao\nls\nquit\n')
    out = subprocess.run([CLIENT_BIN, '-p', str(S.port)], input=script, capture_output=True, text=True,
                         cwd=tmp, timeout=120).stdout
    with open(os.path.join(WORK, 'cclient_output.txt'), 'w') as f:
        f.write(out)
    same = os.path.exists(os.path.join(tmp, 'output.bin')) and filecmp.cmp(
        os.path.join(tmp, 'input.bin'), os.path.join(tmp, 'output.bin'), shallow=False)
    check(14, 'Client C (fs_client): put rồi get qua dòng lệnh, file tải về giống hệt bản gốc (so sánh từng byte)',
          '[OK] Upload thành công' in out and '[OK] Download thành công' in out and same)
    into = os.path.join(tmp, 'tai_ve', 'input.bin')
    check(14, 'Client C: "put file thu_muc/" và "get file thu_muc_cục_bộ" đặt file vào trong thư mục, giữ nguyên tên',
          re.search(r'\] /thu_muc/input\.bin', out) and os.path.exists(into) and
          filecmp.cmp(os.path.join(tmp, 'input.bin'), into, shallow=False))
    check(13, 'Client C hiển thị danh sách thư mục (ls) với kích thước, thời gian, thư mục con',
          'du_lieu.bin' in out and '3.0 MB' in out and 'ban_sao/' in out and '[CliGroup] /thu_muc' in out)


def t_cclient_resume(S):
    """Client C thật: nhấn Ctrl+C (SIGINT) giữa lúc truyền rồi chạy lại lệnh để tiếp tục."""
    I = 15
    tmp = os.path.join(WORK, 'cresume')
    os.makedirs(tmp, exist_ok=True)
    src, dst = os.path.join(tmp, 'big.bin'), os.path.join(tmp, 'out.bin')
    size = 400 * MB + 12345
    with open(src, 'wb') as f:
        left = size
        while left:
            n = min(4 * MB, left)
            f.write(os.urandom(n))
            left -= n
    p = subprocess.Popen([CLIENT_BIN, '-p', str(S.port)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True, cwd=tmp, bufsize=1)
    out = []
    threading.Thread(target=lambda: [out.append(l) for l in p.stdout], daemon=True).start()

    def send(cmd):
        p.stdin.write(cmd + '\n')
        p.stdin.flush()

    def wait_for(pattern, start, timeout):
        end = time.time() + timeout
        while time.time() < end:
            for i in range(start, len(out)):
                if re.search(pattern, out[i]):
                    return i + 1
            time.sleep(0.02)
        return 0

    def wait_size(fn, minimum, timeout=30):
        end = time.time() + timeout
        while time.time() < end:
            if fn() > minimum:
                return True
            time.sleep(0.01)
        return False

    def part_size():
        d = os.path.join(S.datadir, 'parts')
        return max([os.path.getsize(os.path.join(d, f)) for f in os.listdir(d)] or [0])

    def local_part():
        return os.path.getsize(dst + '.part') if os.path.exists(dst + '.part') else 0

    for cmd in ['register resumer resume123', 'login resumer resume123', 'create ResumeG', 'use ResumeG']:
        send(cmd)
    k = wait_for(r'Đang làm việc trong nhóm', 0, 10)
    for f in os.listdir(os.path.join(S.datadir, 'parts')):
        os.remove(os.path.join(S.datadir, 'parts', f))     # chỉ theo dõi file tạm của lần upload này
    send('put big.bin')
    wait_size(part_size, 20 * MB)
    p.send_signal(signal.SIGINT)                            # Ctrl+C giữa lúc upload
    k1 = wait_for(r'\[TẠM DỪNG\] Đã tạm dừng upload', k, 20)
    send('put big.bin')
    k2 = wait_for(r'Server đã có .* tiếp tục', k1, 20)
    k3 = wait_for(r'\[OK\] Upload thành công', k2, 180)
    check(I, 'Client C: Ctrl+C khi đang upload -> gửi ABORT, tạm dừng; chạy lại "put" -> tiếp tục từ chỗ dừng, SHA-256 khớp',
          k1 and k2 and k3, ''.join(out[-6:]))
    send('get big.bin out.bin')
    wait_size(local_part, 20 * MB)
    p.send_signal(signal.SIGINT)                            # Ctrl+C giữa lúc download
    k4 = wait_for(r'\[TẠM DỪNG\] Đã tải', k3, 20)
    paused = local_part()
    send('get big.bin out.bin')
    k5 = wait_for(r'Đã có .* tiếp tục', k4, 20)
    k6 = wait_for(r'\[OK\] Download thành công', k5, 180)
    send('quit')
    try:
        p.wait(timeout=10)
    except subprocess.TimeoutExpired:
        p.kill()
    same = os.path.exists(dst) and filecmp.cmp(src, dst, shallow=False)
    check(I, f'Client C: Ctrl+C khi đang download -> giữ {paused / MB:.0f} MB trong .part; chạy lại "get" -> tải tiếp, '
             f'file cuối giống hệt bản gốc (so sánh từng byte)', k4 and k5 and k6 and same, ''.join(out[-6:]))
    with open(os.path.join(WORK, 'cclient_resume_output.txt'), 'w') as f:
        f.write(''.join(out))
    for fn in (src, dst):
        if os.path.exists(fn):
            os.remove(fn)


def t_io(S):
    I = 2
    N = 50
    results = []
    lock = threading.Lock()
    barrier = threading.Barrier(N)

    def worker(i):
        try:
            c = Client(S.port)
            u = f'conc{i:02d}'
            barrier.wait(timeout=30)                       # cùng xuất phát
            assert c.code('REGISTER', u, 'pw1234') == 200
            assert c.code('LOGIN', u, 'pw1234') == 200
            assert c.code('GROUP_CREATE', f'G_{u}') == 200
            data = os.urandom(256 * 1024)
            code, msg, _, _ = c.upload(f'G_{u}', 'f.bin', data)
            assert code == 200, (code, msg)
            code, info = c.download(f'G_{u}', 'f.bin')
            assert code == 200 and info['data'] == data
            c.close()
            r = True
        except Exception as e:                             # noqa
            r = repr(e)
        with lock:
            results.append(r)

    th = [threading.Thread(target=worker, args=(i,)) for i in range(N)]
    t0 = time.time()
    for t in th:
        t.start()
    for t in th:
        t.join()
    ok = results.count(True)
    errs = [r for r in results if r is not True][:2]
    check(I, f'{N} client đồng thời (đăng ký, đăng nhập, tạo nhóm, upload + download 256 KB) đều thành công',
          ok == N, f'{ok}/{N} {errs}')
    metric(f'{N} client đồng thời hoàn tất', f'{time.time() - t0:.2f} s')

    slow = socket.create_connection(('127.0.0.1', S.port))
    slow.sendall(b'\x01\x00\x00')                          # gửi 3/5 byte header rồi "treo"
    c = Client(S.port)
    t0 = time.perf_counter()
    code = c.code('PING')
    dt = (time.perf_counter() - t0) * 1000
    check(I, f'Client "treo" giữa chừng một frame không chặn client khác (PING {dt:.2f} ms)', code == 200 and dt < 500)
    slow.close()

    G = connect_login(S.port, 'gina', PW['gina'])
    G.upload('DoAn', 'BaoCao/rst.bin', size=8 * MB, source=Pattern(9), stop_at=2 * MB, how='rst')
    alive = c.code('PING') == 200
    G = connect_login(S.port, 'gina', PW['gina'])
    check(I, 'Client ngắt đột ngột (RST) khi đang upload: server không sập, phiên được dọn, đăng nhập lại được',
          alive and G.code('WHOAMI') == 200)
    G.close()

    time.sleep(0.3)
    fd0 = fd_count(S.p.pid)
    for i in range(200):
        x = Client(S.port)
        if i % 2:
            x.rst_close()
        else:
            x.close()
    time.sleep(1.0)
    fd1 = fd_count(S.p.pid)
    check(I, f'200 lần kết nối/ngắt liên tiếp (FIN và RST) không rò rỉ file descriptor ({fd0} -> {fd1})',
          fd1 - fd0 <= 3 and c.code('PING') == 200)
    c.close()

    S2 = Server(os.path.join(WORK, 'server2'), ['-m', '3', '-t', '2'])
    S2.start()
    time.sleep(0.3)
    cs = [Client(S2.port) for _ in range(3)]
    extra = Client(S2.port, greet=False)
    code, msg, _ = extra.recv_res()
    check(I, 'Giới hạn số kết nối đồng thời: với -m 3, kết nối thứ 4 nhận 503 và bị đóng',
          code == 503 and is_closed(extra) and all(x.code('PING') == 200 for x in cs))
    for x in cs:
        x.close()
    time.sleep(0.3)
    c = Client(S2.port)
    t0 = time.time()
    closed = is_closed(c, wait=8)
    dt = time.time() - t0
    check(I, f'Kết nối không hoạt động bị server đóng sau idle timeout (SO_RCVTIMEO = 2s, thực tế {dt:.1f}s)',
          closed and 1.5 < dt < 6)
    S2.stop()

    if socket.has_ipv6:
        try:
            c6 = socket.create_connection(('::1', S.port), timeout=3)
            c6.close()
            v6 = True
        except OSError:
            v6 = False
        metric('Kết nối qua IPv6 (::1) tới socket dual-stack', 'được' if v6 else 'không (máy không hỗ trợ IPv6 loopback)')


def t_log(S):
    I = 18
    path = os.path.join(S.datadir, 'server.log')
    text = open(path, encoding='utf-8').read() if os.path.exists(path) else ''
    lines = text.splitlines()
    check(I, f'Có file nhật ký server_data/server.log ({len(lines)} dòng)', len(lines) > 100)
    check(I, 'Mỗi dòng bắt đầu bằng dấu thời gian YYYY-MM-DD HH:MM:SS',
          lines and all(re.match(r'\d{4}-\d\d-\d\d \d\d:\d\d:\d\d ', l) for l in lines))
    check(I, 'Ghi kết nối / ngắt kết nối kèm địa chỉ IP:port và lý do',
          re.search(r'\[127\.0\.0\.1:\d+\] CONNECT', text) and re.search(r'DISCONNECT: .+', text))
    pats = [r'alice LOGIN "alice" \*\*\* -> 200', r'bob UPLOAD "DoAn" .* -> 200', r'DOWNLOAD "DoAn" .* -> 200',
            r'alice DELETE "DoAn" .* -> 200', r'alice KICK "DoAn" "frank" -> 200', r'bob REQUEST_APPROVE .* -> 403']
    miss = [p for p in pats if not re.search(p, text)]
    check(I, 'Ghi từng thao tác: tài khoản, lệnh, tham số, mã kết quả (đăng nhập, upload, download, xóa, nhóm...)', not miss, str(miss))
    check(I, 'Ghi cả các thao tác bị từ chối (401, 403, 409...)',
          re.search(r'-> 403 ', text) and re.search(r'-> 401 ', text) and re.search(r'-> 409 ', text))
    check(I, 'Ghi dung lượng, thời gian và tốc độ truyền file', re.search(r'MB trong [\d.]+s, [\d.]+ MB/s\)', text))
    check(I, 'Không ghi mật khẩu vào log', not any(pw in text for pw in list(PW.values()) + ['alice123']))


def t_restart(S):
    rc = S.stop()
    check(2, 'Tắt server êm bằng SIGINT: đóng socket lắng nghe, lưu dữ liệu, mã thoát 0', rc == 0, f'rc={rc}')
    S.start()
    try:
        A = connect_login(S.port, 'alice', PW['alice'])
        ok = True
    except ProtoError:
        ok = False
    check(3, 'Tài khoản (cả mật khẩu đã đổi) được lưu bền vững sau khi khởi động lại server', ok)
    if not ok:
        return
    g = groups_of(A)
    check(6, 'Nhóm, trưởng nhóm, thành viên được lưu bền vững sau khi khởi động lại server',
          g.get('DoAn', [None, None])[1] == 'alice' and 'bob' in members_of(A, 'DoAn'))
    check(13, 'Nội dung thư mục còn nguyên sau khi khởi động lại server', 'readme.txt' in (names_in(A, 'DoAn', '') or []))
    A.close()


# ---------------------------------------------------------------------------
# Báo cáo
# ---------------------------------------------------------------------------

def write_report(args, started, elapsed):
    total_pts = sum(p for _, _, p in REQUIREMENTS)
    rows, score, npass, ntotal = [], 0.0, 0, 0
    for no, name, pts in REQUIREMENTS:
        cs = CHECKS[no]
        p = sum(1 for c in cs if c[1])
        s = pts * p / len(cs) if cs else 0.0
        score += s
        npass += p
        ntotal += len(cs)
        rows.append((no, name, pts, p, len(cs), s))

    cc = subprocess.run(['cc', '--version'], capture_output=True, text=True).stdout.splitlines()[0]
    L = []
    L.append('# Báo cáo chấm điểm tự động - Đề tài 5: Xây dựng ứng dụng chia sẻ file\n')
    L.append(f'- Thời điểm chạy: {started:%Y-%m-%d %H:%M:%S}, thời gian chạy {elapsed:.1f} giây')
    L.append(f'- Môi trường: {platform.system()} {platform.machine()}, {cc}, Python {platform.python_version()}')
    L.append(f'- Lệnh: `python3 tests/grader.py --big-mb {args.big_mb}`')
    L.append('- Cách chấm: mỗi hạng mục trong thang điểm của đề được ánh xạ tới một nhóm kiểm thử tự động. '
             'Điểm hạng mục = điểm tối đa × (số kiểm thử đạt / tổng số kiểm thử của hạng mục). '
             'Bộ chấm dùng một client Python độc lập tự hiện thực giao thức theo tài liệu (không dùng lại mã C), '
             'cộng thêm kịch bản đầu-cuối chạy client C `fs_client`.\n')
    L.append(f'## Tổng kết: **{score:.2f} / {total_pts} điểm** - {npass}/{ntotal} kiểm thử đạt\n')
    L.append('| # | Hạng mục (theo thang điểm của đề) | Điểm tối đa | Kiểm thử đạt | Điểm đạt |')
    L.append('|---|---|---:|---:|---:|')
    for no, name, pts, p, n, s in rows:
        L.append(f'| {no} | {name} | {pts} | {p}/{n} | {s:.2f} |')
    L.append(f'| | **Tổng** | **{total_pts}** | **{npass}/{ntotal}** | **{score:.2f}** |\n')
    if METRICS:
        L.append('## Số liệu đo được\n')
        L.append('| Chỉ số | Giá trị |')
        L.append('|---|---|')
        for k, v in METRICS:
            L.append(f'| {k} | {v} |')
        L.append('')
    L.append('## Chi tiết từng hạng mục\n')
    for no, name, pts, p, n, s in rows:
        L.append(f'### {no}. {name} - {s:.2f}/{pts} điểm ({p}/{n} kiểm thử)\n')
        for desc, ok, detail in CHECKS[no]:
            L.append(f'- {"✅" if ok else "❌"} {desc}' + (f' *(chi tiết: {detail})*' if detail and not ok else ''))
        L.append('')
    L.append('## Giới hạn của việc chấm tự động\n')
    L.append('- Bộ chấm kiểm tra hành vi quan sát được qua giao thức và dữ liệu trên đĩa của server; '
             'nó không đánh giá chất lượng trình bày, báo cáo hay phần vấn đáp. Giáo viên có thể chấm khác.')
    L.append('- Các phép đo tốc độ chạy trên loopback (cùng máy), không phản ánh băng thông mạng LAN/Internet thực tế.')
    L.append('- Những điểm đề bài không nói rõ (ai được copy/di chuyển, trưởng nhóm rời nhóm...) được chấm theo '
             'quy ước thiết kế ghi trong docs/1-tong-quan-va-yeu-cau.md.')
    with open(os.path.join(ROOT, 'BAO_CAO_CHAM_DIEM.md'), 'w', encoding='utf-8') as f:
        f.write('\n'.join(L) + '\n')
    return rows, score, total_pts, npass, ntotal


def main():
    ap = argparse.ArgumentParser(description='Kiểm thử + chấm điểm tự động đề tài 5')
    ap.add_argument('--big-mb', type=int, default=1024, help='kích thước file lớn (MB), mặc định 1024')
    ap.add_argument('--keep', action='store_true', help='giữ lại dữ liệu server sau khi chạy')
    args = ap.parse_args()

    print('== Biên dịch ==')
    r = subprocess.run(['make'], cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout, r.stderr)
        sys.exit('Biên dịch thất bại')
    warn = [l for l in (r.stdout + r.stderr).splitlines() if 'warning' in l]
    print(f'  OK ({len(warn)} cảnh báo)')

    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)
    started = datetime.datetime.now()
    t_start = time.time()
    S = Server(os.path.join(WORK, 'server_data'))
    S.start()
    U = {}

    def run(title, fn, *a, item=None):
        print(f'\n== {title} ==')
        try:
            fn(*a)
        except Exception as e:                             # noqa
            traceback.print_exc()
            check(item or 1, f'{title}: kiểm thử bị lỗi ngoại lệ', False, repr(e))

    try:
        run('1. Xử lý truyền dòng (framing)', t_stream, S, item=1)
        run('3. Đăng ký & quản lý tài khoản', t_accounts, S, item=3)
        run('4. Đăng nhập & quản lý phiên', t_sessions, S, item=4)
        for u in ['alice', 'bob', 'carol', 'dave', 'eve', 'frank', 'gina']:
            U[u] = connect_login(S.port, u, PW[u])
        run('6. Tạo nhóm', t_group_create, S, U, item=6)
        run('9. Yêu cầu tham gia & phê duyệt', t_join, S, U, item=9)
        run('10. Mời tham gia & phê duyệt', t_invite, S, U, item=10)
        run('7. Liệt kê nhóm', t_group_list, S, U, item=7)
        run('8. Liệt kê thành viên', t_member_list, S, U, item=8)
        run('13. Liệt kê nội dung thư mục', t_list, S, U, item=13)
        run('14. Upload / Download', t_updown, S, U, item=14)
        run('15. File kích thước lớn', t_big, S, U, args.big_mb, item=15)
        run('16. Thao tác với file', t_fileops, S, U, item=16)
        run('17. Thao tác với thư mục', t_dirops, S, U, item=17)
        run('5. Kiểm soát quyền truy cập', t_access, S, U, item=5)
        run('12. Xóa thành viên', t_kick, S, U, item=12)
        run('11. Rời nhóm', t_leave, S, U, item=11)
        run('13/14. Kịch bản đầu-cuối với client C', t_cclient, S, item=14)
        run('15. Client C: tạm dừng (Ctrl+C) và tiếp tục truyền', t_cclient_resume, S, item=15)
        for c in U.values():
            c.close()
        run('2. Cơ chế vào/ra socket trên server', t_io, S, item=2)
        run('18. Ghi log hoạt động', t_log, S, item=18)
        run('Khởi động lại server (tính bền vững)', t_restart, S, item=2)
    finally:
        S.stop()
        try:
            shutil.copy(os.path.join(S.datadir, 'server.log'), os.path.join(ROOT, 'tests', 'last_run_server.log'))
        except OSError:
            pass
        if not args.keep:
            shutil.rmtree(WORK, ignore_errors=True)

    rows, score, total, npass, ntotal = write_report(args, started, time.time() - t_start)
    print('\n' + '=' * 78)
    print(f'{"#":>2}  {"Hạng mục":<58}{"Đạt":>7}{"Điểm":>11}')
    for no, name, pts, p, n, s in rows:
        print(f'{no:>2}  {name[:57]:<58}{f"{p}/{n}":>7}{f"{s:.2f}/{pts}":>11}')
    print('=' * 78)
    print(f'TỔNG: {score:.2f}/{total} điểm  ({npass}/{ntotal} kiểm thử đạt)')
    print('Báo cáo chi tiết: BAO_CAO_CHAM_DIEM.md')
    return 0 if npass == ntotal else 1


if __name__ == '__main__':
    sys.exit(main())
