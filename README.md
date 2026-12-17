# FileShare: ứng dụng chia sẻ file theo nhóm

Đây là đề tài 5 môn Lập trình mạng: *Xây dựng ứng dụng chia sẻ file* (giao thức tự định nghĩa, 30 điểm).

Dự án gồm một **server đa luồng** và một **client dòng lệnh**, đều viết bằng C thuần trên POSIX socket. Hai bên giao tiếp bằng giao thức tự thiết kế **FileShare/1.0** trên TCP.

## Nhóm thực hiện

| Thành viên | MSSV | Phụ trách | Tiêu chí (theo thang điểm của đề) | Điểm |
|---|---|---|---|---:|
| Nguỵ Khắc Phi Long | 20210966 | Quản lý file và thư mục: liệt kê thư mục, upload/download, file lớn (tạm dừng, tiếp tục, SHA-256), thao tác file, thao tác thư mục | 13–17 | 11 |
| Nguyễn Đăng Khánh | 202416948 | Quản lý nhóm: tạo nhóm, liệt kê nhóm và thành viên, xin vào nhóm và phê duyệt, mời và phê duyệt, rời nhóm, xóa thành viên | 6–12 | 9 |
| Vũ Ngọc Dương | 202416904 | Mạng lõi và tài khoản: truyền dòng (frame TLV), vào/ra socket trên server, đăng ký, đăng nhập và phiên, kiểm soát quyền, ghi log | 1–5, 18 | 10 |

## Tính năng

- **Tài khoản:**
  - Đăng ký, đăng nhập, đăng xuất, đổi mật khẩu.
  - Mật khẩu lưu dạng salt + SHA-256 lặp; sai nhiều lần thì bị khóa tạm.
  - Mỗi tài khoản chỉ một phiên.
- **Nhóm:**
  - Tạo nhóm; người tạo là trưởng nhóm.
  - Liệt kê nhóm và thành viên (kèm trạng thái online).
  - Xin vào nhóm và được duyệt; được mời và đồng ý.
  - Rời nhóm (trưởng nhóm rời thì chuyển quyền); xóa thành viên.
- **File và thư mục**, mỗi nhóm có một thư mục riêng:
  - Liệt kê, tạo thư mục con, upload, download.
  - Copy file và thư mục (đệ quy).
  - **Chỉ trưởng nhóm** được đổi tên, xóa, di chuyển.
- **File lớn bất kỳ:**
  - Truyền theo khối 64 KiB; bộ nhớ server không đổi theo kích thước file.
  - Kiểm tra SHA-256 đầu-cuối.
  - **Tạm dừng (Ctrl+C) và tiếp tục** cho cả upload lẫn download.
- **Ghi log:** mọi yêu cầu (trừ PING, để log không bị nhiễu) được ghi kèm thời gian, IP:port, tài khoản, kết quả và tốc độ truyền; kết nối, ngắt kết nối và lý do ngắt cũng được ghi.

## Bắt đầu nhanh

```bash
make
```

```bash
./fs_server -p 9000
```

Mở terminal khác và chạy client:

```bash
./fs_client -p 9000
```

```text
fs:(khách):/> register alice alice123
fs:(khách):/> login alice alice123
fs:alice:/> create DoAn
fs:alice:/> use DoAn
fs:alice@DoAn:/> put bao_cao.pdf
fs:alice@DoAn:/> ls
```

Gõ `help` để xem toàn bộ lệnh.

## Giao diện web

Ngoài client dòng lệnh, ứng dụng có giao diện web dựng theo khung của dự án mẫu (React + Tailwind). Trình duyệt nói chuyện với `fs_server` qua cầu nối `gui/gateway.py`, cầu nối nói giao thức FileShare/1.0 thay cho trình duyệt:

```bash
python3 gui/gateway.py --port 8100 --server 127.0.0.1:9000
```

Mở `http://127.0.0.1:8100`. Chi tiết và bảng đối chiếu tính năng: [docs/8-giao-dien-web.md](docs/8-giao-dien-web.md).

## Kiểm thử và chấm điểm tự động

```bash
make test
```

Bộ chấm khởi động server và chạy **151 kiểm thử** bằng hai loại client: một client Python độc lập, viết theo đặc tả giao thức, và client C thật. Mỗi kiểm thử được ánh xạ vào **18 hạng mục** của thang điểm đề bài. Kết quả được ghi vào [BAO_CAO_CHAM_DIEM.md](BAO_CAO_CHAM_DIEM.md).

**Kết quả lần chạy gần nhất (macOS arm64): 151/151 kiểm thử, 30.00/30 điểm.**

Số đo trên loopback:

| Chỉ số | Giá trị |
|---|---|
| Upload/download 1 GiB | ≈ 120 MB/s |
| RSS server khi upload | ≈ 3 MB |
| 50 client đồng thời | ≈ 0,2 s |
| Độ trễ khứ hồi PING | ≈ 0,1 ms |

## Cấu trúc

```
common/   net.c (framing, socket), proto.c, sha256.c, util.c (dùng chung)
server/   main.c (accept + luồng), handlers.c (27 lệnh), db.c, fsops.c, log.c
client/   main.c (CLI)
gui/      gateway.py (cầu nối HTTP ↔ FileShare/1.0), src/ (giao diện React), dist/ (bản build), test_gateway.py
tests/    grader.py (bộ kiểm thử + chấm điểm)
scripts/  demo_setup.sh, tan_cong_thu.py (phục vụ demo)
docs/     tài liệu chi tiết
```

## Tài liệu

1. [Tổng quan, yêu cầu, quy ước thiết kế, bảng truy vết](docs/1-tong-quan-va-yeu-cau.md)
2. [Kiến trúc](docs/2-kien-truc.md)
3. [Đặc tả giao thức FileShare/1.0](docs/3-giao-thuc.md)
4. [Kiến thức lập trình mạng trong dự án + câu hỏi vấn đáp](docs/4-kien-thuc-lap-trinh-mang.md)
5. [Hướng dẫn cài đặt và sử dụng](docs/5-huong-dan-su-dung.md)
6. [Kiểm thử và chấm điểm tự động](docs/6-kiem-thu-va-cham-diem.md)
7. [Kịch bản demo](docs/7-kich-ban-demo.md)
8. [Giao diện web và đối chiếu tính năng](docs/8-giao-dien-web.md)

## Giới hạn đã biết

- Chưa mã hóa đường truyền (không có TLS): mật khẩu và dữ liệu đi dạng rõ.
- Mới kiểm thử trên macOS. Mã nguồn chỉ dùng API POSIX nhưng chưa được biên dịch thử trên Linux.
- Mô hình thread-per-connection phù hợp với vài nghìn kết nối; quy mô lớn hơn nên chuyển sang `epoll`/`kqueue`.
