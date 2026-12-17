#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Demo "server không tin client": một client tự chế gửi thẳng các frame độc hại,
bỏ qua mọi kiểm tra phía giao diện của fs_client.

    python3 scripts/tan_cong_thu.py [--port 9000] [--group DoAn]

Cần server đang chạy và đã có nhóm (mặc định "DoAn"). Script tự đăng ký
tài khoản "dave" (người ngoài nhóm) nếu chưa có.
"""
import argparse
import socket
import struct


def frame(t, payload):
    return struct.pack('!BI', t, len(payload)) + payload


class C:
    def __init__(self, port):
        self.s = socket.create_connection(('127.0.0.1', port))
        self.res()                                     # lời chào

    def exact(self, n):
        b = b''
        while len(b) < n:
            x = self.s.recv(n - len(b))
            if not x:
                raise EOFError('server đã đóng kết nối')
            b += x
        return b

    def res(self):
        t, n = struct.unpack('!BI', self.exact(5))
        p = self.exact(n).decode().split('\n')
        return f'{p[0]} {p[1]}'

    def req(self, *f):
        self.s.sendall(frame(1, '\n'.join(f).encode()))
        return self.res()


def show(title, result):
    print(f'  {title:<62} -> {result}')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', type=int, default=9000)
    ap.add_argument('--group', default='DoAn')
    a = ap.parse_args()
    g = a.group

    c = C(a.port)
    print('== Chưa đăng nhập')
    show(f'LIST {g} /', c.req('LIST', g, ''))
    c.req('REGISTER', 'dave', 'dave1234')
    print('== Đăng nhập dave (KHÔNG phải thành viên nhóm)')
    show('LOGIN dave', c.req('LOGIN', 'dave', 'dave1234'))
    show(f'LIST {g} / (đọc trộm thư mục nhóm)', c.req('LIST', g, ''))
    show(f'UPLOAD {g} virus.exe (ghi trộm)', c.req('UPLOAD', g, 'virus.exe', '100'))
    show(f'KICK {g} alice (giả làm trưởng nhóm)', c.req('KICK', g, 'alice'))
    print('== Path traversal (thoát khỏi thư mục nhóm)')
    c.req('GROUP_CREATE', 'NhomDave')
    show('DOWNLOAD NhomDave ../../users.db', c.req('DOWNLOAD', 'NhomDave', '../../users.db', '0'))
    show('LIST NhomDave ../..', c.req('LIST', 'NhomDave', '../..'))
    show('MKDIR NhomDave .an_giau', c.req('MKDIR', 'NhomDave', '.an_giau'))
    print('== Frame giả mạo')
    c.s.sendall(struct.pack('!BI', 1, 0x7FFFFFFF))     # khai báo payload 2 GiB
    show('Header khai báo Length = 2 GiB (làm cạn RAM server?)', c.res())
    try:
        c.req('PING')
        print('  !! kết nối vẫn mở')
    except (EOFError, ConnectionError):
        print('  Server đã đóng kết nối độc hại; các client khác không bị ảnh hưởng.')
    c2 = C(a.port)
    show('Kết nối mới: PING (server vẫn sống)', c2.req('PING'))


if __name__ == '__main__':
    main()
