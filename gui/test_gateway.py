#!/usr/bin/env python3
"""
Kiểm thử tự động cầu nối gateway.py: dựng fs_server + gateway trên cổng trống, gọi API
như giao diện web gọi, kiểm tra đủ các lệnh của giao thức đi qua cầu nối.

    python3 gui/test_gateway.py          (chạy từ thư mục FileShare, cần đã make)
"""
import hashlib
import http.client
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OK = FAIL = 0


def check(desc, cond, detail=''):
    global OK, FAIL
    if cond:
        OK += 1
        print(f'  [ĐẠT] {desc}')
    else:
        FAIL += 1
        print(f'  [LỖI] {desc} {detail}')


def free_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    p = s.getsockname()[1]
    s.close()
    return p


def wait_port(port, t=10):
    end = time.time() + t
    while time.time() < end:
        try:
            socket.create_connection(('127.0.0.1', port), 0.3).close()
            return
        except OSError:
            time.sleep(0.05)
    raise RuntimeError(f'cổng {port} không mở')


class Browser:
    """Một 'trình duyệt': giữ cookie phiên, gọi API của gateway."""

    def __init__(self, port):
        self.port, self.cookie = port, None

    def call(self, method, path, body=None, raw=None, headers=None):
        c = http.client.HTTPConnection('127.0.0.1', self.port, timeout=60)
        h = dict(headers or {})
        if self.cookie:
            h['Cookie'] = self.cookie
        data = raw if raw is not None else (json.dumps(body).encode() if body is not None else None)
        if body is not None:
            h['Content-Type'] = 'application/json'
        c.request(method, path, body=data, headers=h)
        r = c.getresponse()
        sc = r.getheader('Set-Cookie')
        if sc:
            v = sc.split(';')[0]
            self.cookie = None if v.endswith('=') else v
        out = r.read()
        c.close()
        return r.status, out, r

    def j(self, method, path, body=None):
        st, out, _ = self.call(method, path, body)
        return st, json.loads(out)

    def cmd(self, cmd, *args):
        st, d = self.j('POST', '/api/cmd', {'cmd': cmd, 'args': list(args)})
        return d if st == 200 else {'code': None, 'http': st, **d}

    def login(self, server, user, pw):
        return self.j('POST', '/api/login', {'server': server, 'user': user, 'pass': pw})[1]

    def upload(self, group, path, data, stop_after=None):
        st, d = self.j('POST', '/api/upload/start', {'group': group, 'path': path, 'size': len(data)})
        if d.get('code') != 150:
            return d, None
        off = d['offset']
        if stop_after is None:
            st, out, _ = self.call('POST', '/api/upload/data', raw=data,
                                   headers={'Content-Type': 'application/octet-stream'})
            return json.loads(out), off
        # giả lập trình duyệt tạm dừng: gửi một phần thân rồi đóng socket
        s = socket.create_connection(('127.0.0.1', self.port))
        s.sendall((f'POST /api/upload/data HTTP/1.1\r\nHost: x\r\nCookie: {self.cookie}\r\n'
                   f'Content-Type: application/octet-stream\r\nContent-Length: {len(data)}\r\n\r\n').encode())
        s.sendall(data[:stop_after])
        time.sleep(0.3)
        s.shutdown(socket.SHUT_WR)
        try:
            s.recv(4096)
        except OSError:
            pass
        s.close()
        return {'code': 'paused'}, off


def main():
    subprocess.run(['make', '-s'], cwd=ROOT, check=True)
    work = tempfile.mkdtemp(prefix='fsgw_')
    sport, gport = free_port(), free_port()
    srv = subprocess.Popen([os.path.join(ROOT, 'fs_server'), '-p', str(sport), '-d', os.path.join(work, 'data'), '-q'])
    gw = subprocess.Popen([sys.executable, os.path.join(ROOT, 'gui', 'gateway.py'), '--port', str(gport),
                           '--server', f'127.0.0.1:{sport}'], stdout=subprocess.DEVNULL)
    try:
        wait_port(sport)
        wait_port(gport)
        server = f'127.0.0.1:{sport}'
        A, B, C = Browser(gport), Browser(gport), Browser(gport)

        print('== Tài khoản, phiên')
        st, d = A.j('GET', '/api/status')
        check('status khi chưa đăng nhập: loggedIn = false, có server mặc định', not d['loggedIn'] and d['defaultServer'] == server)
        check('REGISTER qua cầu nối', A.j('POST', '/api/register', {'server': server, 'user': 'alice', 'pass': 'alice123'})[1]['code'] == 200)
        check('REGISTER trùng tên -> 409', A.j('POST', '/api/register', {'server': server, 'user': 'alice', 'pass': 'x1234'})[1]['code'] == 409)
        for u in ('bob', 'carol'):
            A.j('POST', '/api/register', {'server': server, 'user': u, 'pass': u + '1234'})
        check('LOGIN sai mật khẩu -> 401, không tạo phiên', A.login(server, 'alice', 'sai') ['code'] == 401 and A.cookie is None)
        d = A.login(server, 'alice', 'alice123')
        check('LOGIN đúng -> 200, có cookie phiên, mã phiên 16 hex', d['code'] == 200 and A.cookie and len(d['lines'][0]) == 16)
        check('Lệnh khi chưa đăng nhập -> HTTP 401', B.call('POST', '/api/cmd', {'cmd': 'GROUP_LIST', 'args': []})[0] == 401)
        check('Đăng nhập chồng phiên ở trình duyệt khác -> 409', B.login(server, 'alice', 'alice123')['code'] == 409)
        B.login(server, 'bob', 'bob1234')
        C.login(server, 'carol', 'carol1234')
        w = A.cmd('WHOAMI')
        check('WHOAMI trả user, session, address', w['code'] == 200 and w['lines'][0] == 'user\talice')
        p = A.cmd('PING')
        check('PING -> PONG, có thời gian khứ hồi (ms)', p['code'] == 200 and p['msg'] == 'PONG' and p['ms'] >= 0)
        check('Lệnh ngoài danh sách (LOGIN qua /api/cmd) -> HTTP 400', A.call('POST', '/api/cmd', {'cmd': 'LOGIN', 'args': ['a', 'b']})[0] == 400)
        check('Tham số chứa xuống dòng bị chặn -> HTTP 400', A.call('POST', '/api/cmd', {'cmd': 'LIST', 'args': ['a\nb', '']})[0] == 400)
        check('PASSWD sai mật khẩu cũ -> 401', A.cmd('PASSWD', 'sai', 'moi1234')['code'] == 401)
        check('PASSWD đúng -> 200', A.cmd('PASSWD', 'alice123', 'alice456')['code'] == 200)

        print('== Nhóm')
        check('GROUP_CREATE -> 200', A.cmd('GROUP_CREATE', 'DoAn')['code'] == 200)
        g = B.cmd('GROUP_LIST')
        check('GROUP_LIST (bob): DoAn, trưởng nhóm alice, vai trò none', g['lines'] == [g['lines'][0]] and g['lines'][0].split('\t')[:4] == ['DoAn', 'alice', '1', 'none'])
        check('JOIN_REQUEST -> 200', B.cmd('JOIN_REQUEST', 'DoAn')['code'] == 200)
        check('GROUP_LIST (bob): vai trò requested', B.cmd('GROUP_LIST')['lines'][0].split('\t')[3] == 'requested')
        check('REQUEST_LIST (alice) có bob', A.cmd('REQUEST_LIST', 'DoAn')['lines'][0].startswith('bob\t'))
        check('REQUEST_APPROVE -> 200', A.cmd('REQUEST_APPROVE', 'DoAn', 'bob')['code'] == 200)
        check('INVITE carol -> 200', A.cmd('INVITE', 'DoAn', 'carol')['code'] == 200)
        check('INVITE_LIST (carol) có DoAn mời bởi alice', C.cmd('INVITE_LIST')['lines'][0].split('\t')[:2] == ['DoAn', 'alice'])
        check('INVITE_ACCEPT -> 200', C.cmd('INVITE_ACCEPT', 'DoAn')['code'] == 200)
        m = A.cmd('MEMBER_LIST', 'DoAn')
        check('MEMBER_LIST: 3 người, alice leader, đều online', len(m['lines']) == 3 and m['lines'][0].split('\t')[1] == 'leader'
              and all(x.split('\t')[3] == '1' for x in m['lines']))
        check('Thành viên gọi REQUEST_LIST -> 403', B.cmd('REQUEST_LIST', 'DoAn')['code'] == 403)

        print('== Thư mục, file')
        check('MKDIR -> 200', B.cmd('MKDIR', 'DoAn', 'BaoCao')['code'] == 200)
        small = 'Báo cáo cuối kỳ\n'.encode() * 1000
        r, off = B.upload('DoAn', 'BaoCao/bao cao.txt', small)
        check('UPLOAD 2 bước (start → 150 offset 0, data → 200 SHA-256 khớp)', off == 0 and r['code'] == 200 and r['lines'][1] == hashlib.sha256(small).hexdigest())
        check('UPLOAD trùng tên -> 409 ngay ở bước start', B.upload('DoAn', 'BaoCao/bao cao.txt', small)[0]['code'] == 409)
        ls = B.cmd('LIST', 'DoAn', 'BaoCao')
        check('LIST thấy file vừa upload, đúng kích thước', ls['lines'] == [f'F\t{len(small)}\t' + ls['lines'][0].split('\t')[2] + '\tbao cao.txt'])
        st, body, resp = B.call('GET', '/api/download?group=DoAn&path=' + 'BaoCao/bao%20cao.txt')
        check('DOWNLOAD -> HTTP 200, nội dung giống bản gốc, có ETag và Accept-Ranges',
              st == 200 and body == small and resp.getheader('ETag') and resp.getheader('Accept-Ranges') == 'bytes')
        check('DOWNLOAD có tên file UTF-8 trong Content-Disposition', "filename*=UTF-8''bao%20cao.txt" in resp.getheader('Content-Disposition'))
        etag = resp.getheader('ETag')
        st, body, resp = B.call('GET', '/api/download?group=DoAn&path=BaoCao/bao%20cao.txt', headers={'Range': 'bytes=1000-', 'If-Range': etag})
        check('Range: bytes=1000- -> HTTP 206, đúng phần sau offset (DOWNLOAD với offset 1000)',
              st == 206 and body == small[1000:] and resp.getheader('Content-Range') == f'bytes 1000-{len(small) - 1}/{len(small)}')
        st, body, _ = B.call('GET', '/api/download?group=DoAn&path=BaoCao/bao%20cao.txt', headers={'Range': 'bytes=1000-', 'If-Range': '"khac"'})
        check('If-Range không khớp ETag -> tải lại từ đầu (HTTP 200)', st == 200 and body == small)
        check('DOWNLOAD file không tồn tại -> HTTP 404', B.call('GET', '/api/download?group=DoAn&path=khong_co.bin')[0] == 404)
        check('COPY (thành viên) -> 200', B.cmd('COPY', 'DoAn', 'BaoCao/bao cao.txt', '')['code'] == 200)
        check('RENAME bởi thành viên -> 403', B.cmd('RENAME', 'DoAn', 'bao cao.txt', 'moi.txt')['code'] == 403)
        check('RENAME bởi trưởng nhóm -> 200', A.cmd('RENAME', 'DoAn', 'bao cao.txt', 'moi.txt')['code'] == 200)
        check('MOVE bởi trưởng nhóm -> 200', A.cmd('MOVE', 'DoAn', 'moi.txt', 'BaoCao')['code'] == 200)
        check('DELETE bởi trưởng nhóm -> 200', A.cmd('DELETE', 'DoAn', 'BaoCao/moi.txt')['code'] == 200)

        print('== File lớn: tạm dừng và tiếp tục')
        big = os.urandom(24 * 1024 * 1024 + 123)
        r, off = B.upload('DoAn', 'lon.bin', big, stop_after=6 * 1024 * 1024)
        time.sleep(0.5)
        st, s = B.j('GET', '/api/status')
        check('Trình duyệt ngắt giữa chừng: cầu nối gửi ABORT, nhả kết nối (status không còn truyền)', s['transfer'] is None)
        check('Sau khi tạm dừng, lệnh khác vẫn chạy trên cùng kết nối (PING)', B.cmd('PING')['code'] == 200)
        r, off = B.upload('DoAn', 'lon.bin', big)
        check(f'Upload lại: server trả offset > 0 (đã có {off} byte) và hoàn tất 200, SHA-256 khớp',
              off and off > 0 and r['code'] == 200 and r['lines'][1] == hashlib.sha256(big).hexdigest())
        st, body, _ = B.call('GET', '/api/download?group=DoAn&path=lon.bin')
        check('Tải file lớn về giống hệt bản gốc', st == 200 and body == big)

        print('== Tạm dừng trước khi dữ liệu tới')
        st, d = B.j('POST', '/api/upload/start', {'group': 'DoAn', 'path': 'cho.bin', 'size': 1000})
        t0 = time.time()
        B.call('POST', '/api/transfer/cancel', {})
        st, s = B.j('GET', '/api/status')
        check('Đã nhận 150 READY, bấm Dừng khi chưa gửi dữ liệu: cầu nối ABORT ngay, nhả kết nối',
              d['code'] == 150 and s['transfer'] is None and B.cmd('PING')['code'] == 200 and time.time() - t0 < 2)

        print('== Hủy tải xuống (ABORT ngược chiều)')
        c = http.client.HTTPConnection('127.0.0.1', gport, timeout=30)
        c.request('GET', '/api/download?group=DoAn&path=lon.bin', headers={'Cookie': B.cookie})
        resp = c.getresponse()
        resp.read(1024 * 1024)
        time.sleep(0.2)
        st, s = A.j('GET', '/api/status')
        st2, s2 = B.j('GET', '/api/status')
        check('Status trong lúc tải: kind = download, có tiến độ', s2['transfer'] and s2['transfer']['kind'] == 'download')
        check('Lệnh khác trong lúc tải -> HTTP 409 bận', B.call('POST', '/api/cmd', {'cmd': 'PING', 'args': []})[0] == 409)
        B.call('POST', '/api/transfer/cancel', {})
        try:
            got = len(resp.read())
        except (http.client.IncompleteRead, OSError) as e:
            got = len(getattr(e, 'partial', b''))
        c.close()
        time.sleep(0.3)
        check('Bấm Dừng: luồng tải bị cắt trước khi hết file', 1024 * 1024 + got < len(big))
        check('Sau khi dừng, kết nối vẫn dùng tiếp được (PING)', B.cmd('PING')['code'] == 200)

        print('== Rời nhóm, xóa thành viên, đăng xuất')
        check('KICK carol -> 200', A.cmd('KICK', 'DoAn', 'carol')['code'] == 200)
        check('carol bị xóa không LIST được -> 403', C.cmd('LIST', 'DoAn', '')['code'] == 403)
        check('LEAVE (bob) -> 200', B.cmd('LEAVE', 'DoAn')['code'] == 200)
        st, d = A.j('POST', '/api/logout', {})
        check('LOGOUT -> 200, xóa cookie', d['code'] == 200 and A.cookie is None)
        check('Sau đăng xuất, đăng nhập lại được', A.login(server, 'alice', 'alice456')['code'] == 200)

        print('== Mất kết nối tới server')
        srv.terminate()
        srv.wait()
        st, d = A.call('POST', '/api/cmd', {'cmd': 'PING', 'args': []})[0], None
        check('Server tắt: lệnh trả HTTP 401 lost, giao diện quay về đăng nhập', st == 401)
        st, d = A.j('GET', '/api/status')
        check('Status sau khi mất kết nối: loggedIn = false', not d['loggedIn'])
    finally:
        for p in (gw, srv):
            if p.poll() is None:
                p.terminate()
                p.wait()
        shutil.rmtree(work, ignore_errors=True)
    print(f'\nKẾT QUẢ: {OK}/{OK + FAIL} kiểm thử đạt')
    sys.exit(1 if FAIL else 0)


if __name__ == '__main__':
    main()
