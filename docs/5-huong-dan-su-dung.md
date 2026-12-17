# 5. Hướng dẫn cài đặt và sử dụng

## 5.1. Yêu cầu

- macOS hoặc Linux. Đã chạy và kiểm thử trên macOS arm64. Trên Linux mã chỉ dùng API POSIX nhưng chưa được biên dịch thử.
- Trình biên dịch C (`cc`/`gcc`/`clang`) và `make`.
- `python3` (chỉ dùng cho bộ kiểm thử).

## 5.2. Biên dịch

```bash
make
```

Kết quả là hai file chạy: `fs_server` và `fs_client`. Biên dịch với `-Wall -Wextra` không có cảnh báo nào.

## 5.3. Chạy server

```bash
./fs_server -p 9000 -d server_data
```

| Tùy chọn | Ý nghĩa | Mặc định |
|---|---|---|
| `-p cổng` | Cổng lắng nghe | 9000 |
| `-b địa_chỉ` | Chỉ lắng nghe trên địa chỉ này (ví dụ `127.0.0.1`) | mọi địa chỉ IPv4 + IPv6 |
| `-d thư_mục` | Thư mục dữ liệu | `server_data` |
| `-m số` | Số kết nối đồng thời tối đa | 128 |
| `-t giây` | Đóng kết nối không hoạt động sau N giây | 600 |
| `-q` | Không in log ra màn hình (vẫn ghi file) | – |

Nhấn **Ctrl+C** để tắt êm: server lưu dữ liệu, ghi log rồi thoát.

## 5.4. Chạy client

```bash
./fs_client -h 127.0.0.1 -p 9000
```

Muốn chạy trên hai máy trong cùng mạng LAN, thay `127.0.0.1` bằng IP của máy chạy server (xem bằng `ipconfig getifaddr en0` trên macOS hoặc `ip addr` trên Linux), và mở cổng 9000 trên tường lửa.

Dấu nhắc lệnh có dạng `fs:<tài_khoản>@<nhóm>:/<thư_mục_hiện_tại>>`.

### Danh sách lệnh

| Nhóm | Lệnh | Mô tả |
|---|---|---|
| Tài khoản | `register <user> <pass>` | Đăng ký |
| | `login <user> [pass]` | Đăng nhập. Bỏ trống mật khẩu để nhập ẩn. |
| | `logout`, `whoami` | Đăng xuất; xem thông tin phiên |
| | `passwd <cũ> <mới>` | Đổi mật khẩu |
| Nhóm | `groups` | Tất cả nhóm, trưởng nhóm, số thành viên, vai trò của bạn |
| | `create <nhóm>` | Tạo nhóm (bạn là trưởng nhóm) |
| | `join <nhóm>` | Xin tham gia |
| | `requests [nhóm]` | (Trưởng nhóm) xem yêu cầu đang chờ |
| | `approve <nhóm> <user>` / `reject <nhóm> <user>` | (Trưởng nhóm) duyệt / từ chối |
| | `invite <nhóm> <user>` | (Trưởng nhóm) mời |
| | `invites` | Lời mời gửi tới bạn |
| | `accept <nhóm>` / `decline <nhóm>` | Đồng ý / từ chối lời mời |
| | `members [nhóm]` | Thành viên, vai trò, online/offline |
| | `leave <nhóm>` | Rời nhóm |
| | `kick <nhóm> <user>` | (Trưởng nhóm) xóa thành viên |
| Thư mục | `use <nhóm>` | Chọn nhóm làm việc |
| | `pwd`, `cd <thư_mục>`, `ls [thư_mục]` | Điều hướng, liệt kê (`cd ..` để lên một cấp) |
| | `mkdir <thư_mục>` | Tạo thư mục con |
| File | `put <file_cục_bộ> [đích]` | Upload. Ctrl+C để tạm dừng; chạy lại lệnh để **tiếp tục** |
| | `get <file> [file_cục_bộ]` | Download. Ctrl+C để tạm dừng (giữ `*.part`); chạy lại để **tiếp tục** |
| | `cp <nguồn> <đích>` | Sao chép file/thư mục |
| | `mv <nguồn> <đích>` | (Trưởng nhóm) di chuyển |
| | `rename <đường_dẫn> <tên_mới>` | (Trưởng nhóm) đổi tên |
| | `rm <đường_dẫn>` | (Trưởng nhóm) xóa; hỏi xác nhận khi chạy tương tác |
| Khác | `ping` | Đo thời gian khứ hồi |
| | `connect [host] [port]` | Kết nối lại |
| | `help`, `quit` | Trợ giúp; thoát (hoặc Ctrl+D) |

**Tên có khoảng trắng** đặt trong ngoặc kép, ví dụ `put "Báo cáo cuối kỳ.pdf"`.

**Đường dẫn** tương đối tính từ thư mục hiện tại; bắt đầu bằng `/` là tính từ gốc nhóm.

`cp` và `mv` hoạt động như trên Linux: nếu đích là một thư mục đã có, mục được đặt vào trong thư mục đó.

### Phiên làm việc mẫu

```text
fs:(khách):/> login alice
Mật khẩu:
[OK] Đăng nhập thành công
  Mã phiên: 9f2c41d07a6be813
fs:alice:/> create DoAn
[OK] Đã tạo nhóm 'DoAn', bạn là trưởng nhóm
fs:alice:/> use DoAn
[OK] Đang làm việc trong nhóm 'DoAn' (0 mục)
fs:alice@DoAn:/> mkdir BaoCao
[OK] Đã tạo thư mục '/BaoCao'
fs:alice@DoAn:/> put video.mp4 BaoCao/video.mp4
  Upload 'video.mp4' -> [DoAn] /BaoCao/video.mp4
  [##########....................]  33.5%  343.0 MB / 1.0 GB  118.2 MB/s
^C
[TẠM DỪNG] Đã tạm dừng upload, phần đã nhận được giữ lại để tiếp tục
  Chạy lại lệnh put để tiếp tục từ chỗ đã dừng.
fs:alice@DoAn:/> put video.mp4 BaoCao/video.mp4
  Server đã có 343.0 MB từ lần upload trước -> tiếp tục từ vị trí này
  ...
[OK] Upload thành công, SHA-256 khớp
fs:alice@DoAn:/> invite DoAn bob
[OK] Đã gửi lời mời, chờ người được mời đồng ý
```

### Chạy theo kịch bản (không tương tác)

Khi `stdin` không phải terminal, client đọc từng lệnh và in lại lệnh đó (mật khẩu bị che). Chế độ này tiện để tự động hóa:

```bash
printf 'login alice alice456\nuse DoAn\nls\nquit\n' | ./fs_client -p 9000
```

## 5.5. Giao diện web

Chạy server như trên, rồi chạy cầu nối:

```bash
python3 gui/gateway.py --port 8100 --server 127.0.0.1:9000
```

Mở trình duyệt tại `http://127.0.0.1:8100`, nhập máy chủ, tài khoản, mật khẩu. Các màn hình và cách dùng xem [8-giao-dien-web.md](8-giao-dien-web.md).

## 5.6. Xử lý sự cố

| Hiện tượng | Nguyên nhân / cách xử lý |
|---|---|
| `Không mở được cổng 9000: Address already in use` | Đã có server khác chạy trên cổng này. Dùng `-p` khác, hoặc tìm tiến trình bằng `lsof -i :9000`. |
| `Không kết nối được ... Connection refused` | Server chưa chạy, sai IP/cổng, hoặc tường lửa chặn |
| `[LỖI 409] Tài khoản đang đăng nhập ở một phiên khác` | Tài khoản đang mở ở client khác. Thoát client đó; server cũng tự hủy phiên khi kết nối mất. |
| `[LỖI 423] Tài khoản bị tạm khóa ...` | Nhập sai mật khẩu 5 lần; chờ 30 giây |
| `File cục bộ ... đã tồn tại` | `get` không ghi đè file cục bộ; chỉ định tên khác |
| `[LỖI 409] File/thư mục cùng tên đã tồn tại` khi `put` | Upload không ghi đè. Trưởng nhóm `rm` file cũ trước, hoặc đặt tên khác. |
| Muốn xóa dữ liệu thử nghiệm | Tắt server rồi xóa thư mục `server_data` |

## 5.7. Chạy bộ kiểm thử và chấm điểm tự động

```bash
make test
```

Hoặc chọn kích thước file lớn để chạy nhanh hơn:

```bash
python3 tests/grader.py --big-mb 256
```

Kết quả in ra màn hình và được ghi vào `BAO_CAO_CHAM_DIEM.md`. Xem chi tiết ở [6-kiem-thu-va-cham-diem.md](6-kiem-thu-va-cham-diem.md).
