# 2. Kiến trúc hệ thống

## 2.1. Sơ đồ tổng thể

```mermaid
flowchart LR
    subgraph Clients
        C1[fs_client<br/>CLI]
        C2[fs_client]
        C3[Client Python<br/>bộ chấm điểm]
    end
    C1 & C2 & C3 -- "TCP, frame TLV<br/>FileShare/1.0" --> L

    subgraph fs_server
        L["Luồng chính<br/>poll() + accept()"] -->|"pthread_create<br/>(mỗi kết nối 1 luồng)"| T1[client_thread]
        L --> T2[client_thread]
        T1 & T2 --> D["dispatch()<br/>bảng lệnh"]
        D --> H["Handlers<br/>tài khoản · nhóm · file"]
        H -->|mutex g_db| DB[("RAM: users, groups,<br/>members, pending, sessions")]
        DB -->|"ghi tmp + rename"| F1[("*.db")]
        H -->|"mutex g_fs, flock"| FS[("groups/&lt;id&gt;/...<br/>parts/*.part")]
        H --> LOG[("server.log")]
    end
```

## 2.2. Các module

| Thư mục / file | Dòng | Vai trò |
|---|---:|---|
| `common/net.[ch]` | 362 | Gửi/nhận đủ byte, framing TLV, `tcp_listen`, `tcp_connect` có timeout, tùy chọn socket |
| `common/proto.[ch]` | 164 | Tầng thông điệp: tách/ghép trường, phản hồi `MÃ + thông điệp + dữ liệu`, chuỗi động |
| `common/sha256.[ch]` | 144 | SHA-256 (FIPS 180-4) |
| `common/util.[ch]` | 195 | Kiểm tra tên, chuẩn hóa đường dẫn (chống path traversal), số 64 bit, thời gian |
| `server/main.c` | 140 | Đọc tham số, tín hiệu, vòng `poll()`+`accept()`, tạo luồng, giới hạn kết nối, tắt êm |
| `server/handlers.[ch]` | 1260 | Vòng lặp phục vụ một client, điều phối lệnh, 27 lệnh của giao thức |
| `server/db.[ch]` | 478 | Dữ liệu dùng chung, nạp/lưu file, bảng phiên |
| `server/fsops.[ch]` | 176 | Xóa/sao chép đệ quy, liệt kê thư mục (dùng `lstat`, không đi theo symlink) |
| `server/log.[ch]` | 60 | Ghi nhật ký an toàn đa luồng |
| `client/main.c` | 956 | Client dòng lệnh: phân tích lệnh, thanh tiến trình, tạm dừng/tiếp tục bằng Ctrl+C |
| `tests/grader.py` | ~1220 | Client Python độc lập + 151 kiểm thử + chấm điểm |
| `gui/gateway.py` | ~560 | Cầu nối HTTP ↔ FileShare/1.0 cho giao diện web: một kết nối TCP mỗi phiên, upload 2 bước, Range → offset (xem [tài liệu 8](8-giao-dien-web.md)) |
| `gui/src/` | ~1300 | Giao diện web React + Tailwind theo khung của dự án mẫu |

## 2.3. Mô hình vào/ra và đồng thời

### Lựa chọn: thread-per-connection

```
Luồng chính                         Luồng phục vụ (1 / kết nối)
-----------                         ----------------------------
socket/bind/listen                  gửi lời chào "200 FileShare/1.0"
loop:                               loop:
  poll(listen_fd, 500ms)              recv_frame()   <- chặn, có SO_RCVTIMEO
  accept() -> fd mới                  dispatch()     <- xử lý lệnh, có thể truyền file nhiều GB
  quá giới hạn? -> 503, close         lỗi/EOF/timeout -> break
  pthread_create(client_thread)     dọn phiên, close(fd), giảm bộ đếm
```

- **Luồng chính** chỉ nhận kết nối. `poll()` có timeout 500 ms để vòng lặp định kỳ kiểm tra cờ `g_running` (đặt bởi SIGINT/SIGTERM), nhờ đó server tắt êm.
- **Mỗi kết nối một luồng** (detached, stack 1 MiB). Socket ở chế độ blocking, có `SO_RCVTIMEO`/`SO_SNDTIMEO`. Một client chậm hoặc "treo" chỉ chặn luồng của chính nó.
- **Giới hạn kết nối** (`-m`, mặc định 128). Bộ đếm dùng `atomic_int`; kết nối vượt giới hạn nhận `503` rồi bị đóng.

### So sánh với các mô hình khác

| Mô hình | Ưu điểm | Nhược điểm | Ghi chú |
|---|---|---|---|
| Lặp tuần tự (iterative) | Đơn giản nhất | Một client chiếm toàn bộ server | Không dùng được khi có upload dài |
| `fork()` mỗi kết nối | Cô lập tiến trình | Tốn tài nguyên; chia sẻ phiên/nhóm cần IPC | – |
| **Thread-per-connection** | Code tuần tự dễ đọc; truyền file dài tự nhiên | Mỗi luồng tốn stack; khó mở rộng tới hàng chục nghìn kết nối | **Dự án dùng** |
| `select`/`poll`/`epoll` + non-blocking | Một luồng phục vụ hàng nghìn kết nối | Mỗi kết nối phải là máy trạng thái (đang đọc header / payload / đang gửi file…) | Hướng phát triển |

Dự án vẫn dùng `poll()` ở hai chỗ: vòng `accept` và kiểm tra frame ABORT khi đang gửi file (`poll` với timeout 0).

### Đồng bộ dữ liệu dùng chung

| Khóa | Bảo vệ | Quy tắc |
|---|---|---|
| `g_db` (mutex) | users, groups, members, pending, sessions và việc ghi các file `*.db` | Không gửi/nhận qua mạng khi đang giữ khóa. Việc băm mật khẩu (tốn CPU) làm ngoài khóa. |
| `g_fs` (mutex) | Kiểm tra tồn tại + `mkdir`/`rename` (đổi tên, di chuyển, hoàn tất upload) | Chỉ giữ trong khoảng ngắn, không giữ khi copy hoặc truyền dữ liệu |
| `flock()` trên file `.part` | Ngăn hai kết nối cùng ghi một file tạm | Thử khóa không chặn (`LOCK_NB`); bận thì trả 409 |
| `g_loglock` (mutex) | File log | Mỗi dòng log được ghi nguyên vẹn |
| `atomic_int g_active_clients` | Số kết nối đang mở | Không cần khóa |

Quyền truy cập được kiểm tra lại ở **mỗi yêu cầu**, từ dữ liệu trong `g_db`. Vì vậy người bị xóa khỏi nhóm mất quyền ngay, dù vẫn đang đăng nhập.

## 2.4. Vòng đời một kết nối

```mermaid
sequenceDiagram
    participant C as Client
    participant M as Luồng chính
    participant T as client_thread
    C->>M: SYN (connect)
    M->>M: accept() -> fd
    M->>T: pthread_create(fd)
    T-->>C: RES 200 "FileShare/1.0 sẵn sàng"
    C->>T: REQ LOGIN alice ***
    T-->>C: RES 200 "Đăng nhập thành công" + mã phiên
    C->>T: REQ LIST DoAn /
    T-->>C: RES 200 "3 mục" + danh sách
    Note over C,T: ... nhiều yêu cầu khác ...
    C->>T: FIN (close) / RST / im lặng quá idle timeout
    T->>T: hủy phiên, ghi log DISCONNECT, close(fd)
```

## 2.5. Lưu trữ dữ liệu

```
server_data/
├── users.db       tên|salt(hex 16B)|sha256_lặp(hex 32B)|thời_gian_tạo
├── groups.db      id|tên_nhóm|trưởng_nhóm|thời_gian_tạo
├── members.db     id_nhóm|tài_khoản|thời_gian_tham_gia
├── pending.db     id_nhóm|tài_khoản|R(xin vào)/I(được mời)|người_tạo|thời_gian
├── server.log     nhật ký hoạt động
├── groups/
│   ├── 1/         thư mục riêng của nhóm id=1 (cây thư mục, file thật)
│   └── 2/
└── parts/         file upload dở dang: <sha256(nhóm|user|đường_dẫn)>.part
```

- Dữ liệu được nạp vào RAM khi khởi động. Mỗi lần thay đổi, server ghi ra file `.tmp` rồi `rename()` đè lên file cũ. `rename` là thao tác nguyên tử, nên file `.db` không bao giờ bị ghi dở khi server sập.
- Thư mục nhóm đặt theo **id** chứ không theo tên. Nhờ vậy tên nhóm không ảnh hưởng tới đường dẫn trên đĩa.
- File upload được ghi vào `parts/` trước. Chỉ khi kiểm tra đủ kích thước và đúng SHA-256 thì mới `rename()` vào thư mục nhóm. Người khác không bao giờ thấy file dở dang.

## 2.6. Bảo mật

| Mối đe dọa | Biện pháp | Vị trí |
|---|---|---|
| Lộ mật khẩu khi lộ file dữ liệu | Salt ngẫu nhiên 16 byte + SHA-256 lặp 5000 vòng | `hash_password` (`server/handlers.c`) |
| Đo thời gian so sánh hash | So sánh thời gian hằng `const_eq` | `server/handlers.c` |
| Dò mật khẩu | Sai 5 lần liên tiếp: khóa tài khoản 30 giây (423) | `h_login` |
| Path traversal (`../../users.db`) | `normalize_path` từ chối `.`, `..`, tên ẩn, `\`, ký tự điều khiển; chỉ ghép dưới `groups/<id>/` | `common/util.c` |
| Thoát ra ngoài qua symlink | `lstat()`, bỏ qua symlink khi liệt kê/sao chép/xóa | `server/fsops.c` |
| Vượt quyền | Kiểm tra vai trò ở server cho mọi yêu cầu, không tin client | `check_group_locked`, `need_group` |
| Cạn bộ nhớ do frame giả | Giới hạn payload 1 MiB, kiểm tra `Length` trước khi `malloc` | `recv_frame` |
| Gửi dữ liệu thừa / sai lệch | Kiểm tra tổng số byte và SHA-256 trước khi lưu | `h_upload` |
| Lộ mật khẩu qua log | Thay bằng `***` | `log_request`, client `echo_command` |
| Chiếm kết nối | Idle timeout, giới hạn số kết nối | `set_socket_timeout`, `-m` |

**Giới hạn:** dữ liệu truyền trên mạng **chưa được mã hóa** (không có TLS). Hướng phát triển là bọc socket bằng TLS (OpenSSL), chi tiết ở [4-kien-thuc-lap-trinh-mang.md](4-kien-thuc-lap-trinh-mang.md).

## 2.7. Xử lý lỗi và độ bền

- **SIGPIPE:** server bỏ qua tín hiệu này (`SIG_IGN`) và dùng `MSG_NOSIGNAL`/`SO_NOSIGPIPE`. Khi ghi vào socket đã đóng, `send()` trả lỗi `EPIPE` thay vì giết cả tiến trình.
- **Mất kết nối giữa lúc upload:** file `.part` được giữ lại. Lần upload sau, server trả `offset` để client gửi tiếp.
- **Ngắt bởi tín hiệu (`EINTR`):** mọi vòng `send`/`recv`/`read`/`write` đều thử lại.
- **Tắt server bằng Ctrl+C:** đóng socket lắng nghe, lưu toàn bộ dữ liệu, ghi log, thoát với mã 0.
- **Lỗi một client không ảnh hưởng client khác:** mỗi kết nối có luồng và bộ nhớ riêng. Lỗi giao thức chỉ đóng đúng kết nối đó.
