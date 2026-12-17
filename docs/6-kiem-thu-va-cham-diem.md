# 6. Kiểm thử và chấm điểm tự động

## 6.1. Mục tiêu

Sau khi hoàn thành, **tự động đối chiếu từng tính năng với thang điểm của đề và tính điểm**. Mục đích là có bằng chứng lặp lại được, thay vì tự nhận xét "đã làm xong".

## 6.2. Cách hoạt động của `tests/grader.py`

1. Chạy `make`; đếm số cảnh báo biên dịch.
2. Khởi động `fs_server` trên một cổng trống, dữ liệu đặt trong `tests/.work/`.
3. Dùng một **client Python độc lập**, viết lại giao thức chỉ dựa trên [3-giao-thuc.md](3-giao-thuc.md) và không dùng lại mã C. Nếu server và tài liệu lệch nhau, bộ chấm sẽ phát hiện.
4. Chạy **client C thật** (`fs_client`) cho các kịch bản đầu-cuối, kể cả gửi SIGINT (Ctrl+C) giữa lúc truyền.
5. Kiểm tra cả **dữ liệu trên đĩa của server**: file lưu đúng, mật khẩu không lưu dạng rõ, thư mục nhóm được tạo, thư mục bị xóa thật.
6. Đo tài nguyên của tiến trình server: RSS bộ nhớ (`ps`), số file descriptor (`lsof` / `/proc`).
7. Khởi động server thứ hai với `-m 3 -t 2` để thử giới hạn kết nối và idle timeout.
8. Tắt server bằng SIGINT, khởi động lại, kiểm tra dữ liệu còn nguyên.
9. Mỗi kiểm thử gắn với **một hạng mục** của thang điểm. Điểm hạng mục = điểm tối đa × (số đạt / tổng số).
10. In bảng điểm; ghi [BAO_CAO_CHAM_DIEM.md](../BAO_CAO_CHAM_DIEM.md) và `tests/last_run_server.log`.

## 6.3. Danh mục kiểm thử theo hạng mục

| # | Hạng mục | Số kiểm thử | Ví dụ kiểm thử tiêu biểu |
|---|---|---:|---|
| 1 | Truyền dòng | 9 | Gửi frame thành 9 lần 1 byte; 3 frame trong 1 lần send; phản hồi 106 KiB; frame khai báo 2 GiB bị 413 |
| 2 | Vào/ra socket | 7 | 50 client đồng thời; client "treo" không chặn người khác; RST giữa upload; 200 kết nối không rò rỉ fd; `-m 3` thì kết nối thứ 4 nhận 503; idle timeout 2 s; tắt êm mã 0 |
| 3 | Tài khoản | 10 | Trùng tên 409; tên/mật khẩu sai quy tắc 400; users.db chỉ có salt + hash; đổi mật khẩu; lưu bền vững sau khởi động lại |
| 4 | Đăng nhập, phiên | 10 | 401 khi chưa đăng nhập; mã phiên 64 bit; WHOAMI đúng IP; đăng nhập trùng 409; LOGOUT; mất kết nối thì phiên bị hủy; khóa 423 sau 5 lần sai |
| 5 | Quyền truy cập | 7 | Người ngoài bị 403 với 6 lệnh; thành viên bị 403 với DELETE/RENAME/MOVE và các lệnh quản trị; 7 dạng path traversal bị 400 |
| 6 | Tạo nhóm | 7 | Trùng 409; tên sai 400; người tạo là trưởng nhóm; có thư mục riêng trên đĩa |
| 7 | Liệt kê nhóm | 4 | Đủ nhóm, trưởng nhóm, số thành viên; vai trò member/none/requested/invited/leader |
| 8 | Liệt kê thành viên | 5 | Trưởng nhóm đứng đầu; online/offline; người ngoài 403 |
| 9 | Xin vào + duyệt | 12 | Gửi, trùng, duyệt, từ chối; thành viên thường không được duyệt |
| 10 | Mời + duyệt | 10 | Mời, trùng, đồng ý, từ chối; mời người không tồn tại 404 |
| 11 | Rời nhóm | 5 | Thành viên rời; trưởng nhóm rời thì chuyển quyền; thành viên duy nhất không được rời |
| 12 | Xóa thành viên | 5 | Mất quyền ngay dù đang đăng nhập; không tự xóa mình |
| 13 | Liệt kê thư mục | 10 | Thứ tự D trước F; kích thước, thời gian; 404/400; client C hiển thị `ls`; còn nguyên sau khởi động lại |
| 14 | Upload/Download | 13 | Văn bản, nhị phân 5 MB, file rỗng, tên tiếng Việt; trùng tên 409; sai SHA-256 422; gửi thừa byte 400; client C `put`/`get` + `cmp`; `put` vào thư mục |
| 15 | File lớn | 12 | 1 GiB lên/xuống; RSS < 64 MB; resume sau ABORT và sau RST; tải tiếp từ offset; ABORT download; khai báo 5 GiB; 507; Ctrl+C trên client C |
| 16 | Thao tác file | 8 | Đổi tên, copy, copy vào thư mục, di chuyển, xóa; quyền; 409/404 |
| 17 | Thao tác thư mục | 10 | mkdir lồng nhau; đổi tên; copy đệ quy (so sánh cả cây + hash); di chuyển; chặn di chuyển vào chính nó; xóa đệ quy; không xóa được gốc |
| 18 | Ghi log | 7 | Dấu thời gian; IP:port; tài khoản + lệnh + mã kết quả; ghi cả 401/403/409; tốc độ truyền; không lộ mật khẩu |
| | **Tổng** | **151** | |

## 6.4. Kết quả lần chạy gần nhất

Môi trường: macOS arm64, Apple clang 15, Python 3.11; file lớn 1024 MB.

| # | Hạng mục | Đạt | Điểm |
|---|---|---:|---:|
| 1 | Xử lý truyền dòng | 9/9 | 1/1 |
| 2 | Cơ chế vào/ra socket trên server | 7/7 | 2/2 |
| 3 | Đăng ký và quản lý tài khoản | 10/10 | 2/2 |
| 4 | Đăng nhập và quản lý phiên | 10/10 | 2/2 |
| 5 | Kiểm soát quyền truy cập | 7/7 | 2/2 |
| 6 | Tạo nhóm chia sẻ | 7/7 | 1/1 |
| 7 | Liệt kê danh sách nhóm | 4/4 | 1/1 |
| 8 | Liệt kê danh sách thành viên | 5/5 | 1/1 |
| 9 | Yêu cầu tham gia và phê duyệt | 12/12 | 2/2 |
| 10 | Mời tham gia và phê duyệt | 10/10 | 2/2 |
| 11 | Rời nhóm | 5/5 | 1/1 |
| 12 | Xóa thành viên khỏi nhóm | 5/5 | 1/1 |
| 13 | Liệt kê nội dung thư mục | 10/10 | 2/2 |
| 14 | Upload/Download file | 13/13 | 2/2 |
| 15 | Xử lý file kích thước lớn | 12/12 | 2/2 |
| 16 | Thao tác với file | 8/8 | 2/2 |
| 17 | Thao tác với thư mục | 10/10 | 3/3 |
| 18 | Ghi log hoạt động | 7/7 | 1/1 |
| | **Tổng** | **151/151** | **30/30** |

### Số liệu đo được (loopback, cùng một máy)

| Chỉ số | Giá trị |
|---|---|
| Độ trễ khứ hồi PING trung bình | ≈ 0,1 ms |
| Upload 1 GiB (gồm SHA-256 hai đầu) | ≈ 8,5–9 s, ≈ 113–121 MB/s (dao động giữa các lần chạy) |
| Download 1 GiB | ≈ 8,6 s, ≈ 120 MB/s |
| RSS server khi upload 1 GiB | ≈ 2,9 MB (không tăng theo kích thước file) |
| 50 client đồng thời (đăng ký → upload/download 256 KB) | ≈ 0,22 s |
| Tốc độ SHA-256 tự hiện thực (đo riêng) | ≈ 124 MB/s, chính là trần tốc độ truyền |
| Thời gian chạy toàn bộ bộ chấm | ≈ 40 s |

## 6.5. Lỗi thật đã được phát hiện nhờ kiểm thử

| # | Lỗi | Phát hiện bằng | Cách sửa |
|---|---|---|---|
| 1 | **Tải tiếp (resume download) gửi sai dữ liệu.** Hàm băm phần đầu file dùng `pread()`, không dịch con trỏ file. Server vì thế gửi lại từ byte 0 thay vì từ `offset`. File tải về lệch từ byte `offset + 1`, nhưng hai đầu vẫn báo SHA-256 khớp vì cả hai băm đúng thứ đã gửi. | Chạy client C thật với file ngẫu nhiên 900 MB: Ctrl+C giữa lúc `get`, chạy lại `get`, rồi `cmp` báo lệch tại byte 142 082 049 | Thêm `lseek(fd, offset, SEEK_SET)` trước vòng gửi ([server/handlers.c](../server/handlers.c), `h_download`) |
| 2 | **Bộ chấm bỏ sót lỗi 1.** Dữ liệu thử lặp chu kỳ 1 MiB, trùng offset 10 MiB, nên "dữ liệu sai vị trí" lại giống hệt dữ liệu đúng. | Phân tích nguyên nhân lỗi 1 | Đổi chu kỳ thành MiB + 4099 byte; thêm kiểm thử Ctrl+C trên client C. Đã xác nhận bộ chấm mới **báo 2 lỗi trên bản cũ** và **đạt trên bản đã sửa**. |
| 3 | Client in "Đã truyền 858 MB" khi resume, trong khi thực tế chỉ truyền phần còn lại | Đọc output khi resume | In riêng số byte truyền trong lần này và tổng tiến độ |
| 4 | `put file thu_muc/` trả 409 thay vì đặt file vào trong thư mục; `get file thu_muc_cục_bộ` cũng không đặt vào trong thư mục | Chạy tập dượt kịch bản demo | Client tự nối tên file khi đích là thư mục (giống `cp`); thêm kiểm thử ở hạng mục 14 |

Bài học: kiểm tra "hai đầu khớp nhau" là chưa đủ, phải so sánh với **bản gốc độc lập**. Dữ liệu thử cũng phải đủ ngẫu nhiên để không che lỗi.

## 6.6. Giới hạn

- Bộ chấm chỉ kiểm tra hành vi quan sát được qua giao thức và trên đĩa. Nó không đánh giá chất lượng trình bày hay phần vấn đáp. Điểm thật do giáo viên quyết định.
- Mọi số đo đều trên loopback (cùng máy), không phản ánh mạng LAN/Internet có độ trễ và mất gói.
- Chưa chạy kiểm thử trên Linux; mã nguồn chỉ dùng API POSIX.
- Các điểm đề bài để ngỏ được chấm theo quy ước ở [1-tong-quan-va-yeu-cau.md](1-tong-quan-va-yeu-cau.md#14-các-quy-ước-thiết-kế-cho-những-điểm-đề-bài-chưa-nói-rõ).

## 6.7. Kiểm thử thủ công bổ sung (khuyến nghị trước buổi bảo vệ)

1. Chạy server và client trên **hai máy khác nhau** trong cùng mạng LAN; upload file vài GB.
2. Bắt gói bằng Wireshark (`tcp.port == 9000`), chỉ ra frame REQ/RES/DATA và bắt tay 3 bước.
3. Rút dây mạng / tắt Wi-Fi giữa lúc upload, kết nối lại và upload tiếp.
4. Chạy `make test` trên máy Linux của phòng thí nghiệm.
