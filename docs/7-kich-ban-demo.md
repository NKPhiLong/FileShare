# 7. Kịch bản demo (12–15 phút)

Kịch bản dành cho 3 sinh viên. Mọi lệnh và kết quả mong đợi bên dưới đã được **chạy tập dượt thật** trên bản mã hiện tại. Mã phiên, thời gian và cổng client sẽ khác ở mỗi lần chạy.

## 7.0. Chuẩn bị (trước buổi bảo vệ 10 phút)

```bash
./scripts/demo_setup.sh
```

Script này làm các việc sau:

- biên dịch;
- xóa `server_data/` cũ;
- tạo `demo/alice`, `demo/bob`, `demo/carol` cùng các file mẫu;
- tạo `demo/bob/video_lon.bin` 1,5 GB. Máy chậm thì dùng `BIG_MB=500 ./scripts/demo_setup.sh`.

Mở **5 cửa sổ terminal** tại thư mục dự án, xếp thành lưới. Phóng to cỡ chữ (⌘+) để cả phòng đọc được.

| Cửa sổ | Vai | Lệnh khởi động |
|---|---|---|
| T1 | Server | `./fs_server -p 9000` |
| T2 | alice (trưởng nhóm) | `cd demo/alice && ../../fs_client -p 9000` |
| T3 | bob | `cd demo/bob && ../../fs_client -p 9000` |
| T4 | carol | `cd demo/carol && ../../fs_client -p 9000` |
| T5 | Tấn công thử / log | để trống |

**Tùy chọn:** mở Wireshark, chọn giao diện **Loopback (lo0)**, lọc `tcp.port == 9000`.

**Phân vai trình bày** (khớp với phân công trong [tài liệu 1](1-tong-quan-va-yeu-cau.md#16-gợi-ý-phân-công-cho-nhóm-3-sinh-viên)):

- **SV1:** giao thức, tài khoản, phiên, bảo mật.
- **SV2:** nhóm, thành viên, log.
- **SV3:** file, thư mục, file lớn, kiểm thử.

---

## Phần 1 — SV1: Server, giao thức, tài khoản và phiên (≈ 3 phút)

**Lời dẫn:** "Ứng dụng gồm server đa luồng viết bằng C và client dòng lệnh, giao tiếp qua giao thức tự thiết kế FileShare/1.0 trên TCP. Mỗi thông điệp là một frame: 1 byte loại, 4 byte độ dài theo thứ tự byte mạng, rồi tới nội dung."

**Bước 1. T1: khởi động server.** Lệnh: `./fs_server -p 9000`.

Kết quả mong đợi: dòng `SERVER START FileShare/1.0 lắng nghe tại ...:9000 ...`.

Ý cần nói: socket IPv6 dual-stack, `SO_REUSEADDR`, mỗi client một luồng.

**Bước 2. T2: đăng ký alice.** Lệnh: `register alice alice123`.

Kết quả mong đợi: `[OK] Đăng ký tài khoản thành công`.

**Bước 3. T2: đăng ký trùng tên.** Lệnh: `register alice khac123`.

Kết quả mong đợi: `[LỖI 409] Tên tài khoản đã tồn tại`.

**Bước 4. T2: đăng nhập sai mật khẩu.** Lệnh: `login alice` rồi gõ sai mật khẩu.

Kết quả mong đợi: `[LỖI 401] Sai tên đăng nhập hoặc mật khẩu`.

Ý cần nói: mật khẩu nhập ẩn; sai 5 lần thì tài khoản bị khóa 30 giây (423).

**Bước 5. T2: đăng nhập đúng.** Lệnh: `login alice` rồi gõ `alice123`.

Kết quả mong đợi: `[OK] Đăng nhập thành công` kèm `Mã phiên: 6a15…`.

**Bước 6. T2: xem phiên.** Lệnh: `whoami`.

Kết quả mong đợi: các dòng user / session / address `127.0.0.1:57179` / login_time / online_seconds.

Ý cần nói: server biết IP:port của client nhờ `accept()`.

**Bước 7. T3: đăng ký và đăng nhập bob.** Lệnh: `register bob bob12345` rồi `login bob bob12345`.

Kết quả mong đợi: `[OK]` cho cả hai lệnh.

**Bước 8. T3: đăng nhập chồng phiên.** Lệnh: `login alice alice123`.

Kết quả mong đợi: `[LỖI 409] Kết nối này đã đăng nhập, hãy LOGOUT trước`.

**Bước 9. T4: đăng ký và đăng nhập carol.** Lệnh: `register carol carol123` rồi `login carol carol123`.

Kết quả mong đợi: `[OK]`.

**Chỉ sang T1:** mỗi yêu cầu (trừ PING) đều có một dòng log, mật khẩu hiển thị là `***`.

> Nếu có Wireshark: dừng lại 20 giây, chỉ vào gói `LOGIN`, đọc header `01 00 00 00 14`, và nhấn mạnh **mật khẩu đi dạng rõ**, đây là hạn chế đã biết (chưa có TLS).

## Phần 2 — SV2: Nhóm và thành viên (≈ 3,5 phút)

**Bước 10. T2: alice tạo nhóm.** Lệnh: `create DoAn`.

Kết quả mong đợi: `[OK] Đã tạo nhóm 'DoAn', bạn là trưởng nhóm`.

**Bước 11. T3: bob xem danh sách nhóm.** Lệnh: `groups`.

Kết quả mong đợi: dòng `DoAn  alice  1  …  -` (bob chưa có vai trò).

**Bước 12. T3: bob xin vào nhóm.** Lệnh: `join DoAn`, rồi `groups`.

Kết quả mong đợi: `[OK] Đã gửi yêu cầu tham gia...`; cột vai trò đổi thành `đã xin vào (chờ duyệt)`.

**Bước 13. T2: alice xem yêu cầu.** Lệnh: `requests DoAn`.

Kết quả mong đợi: `- bob  gửi lúc …`.

**Bước 14. T2: alice duyệt.** Lệnh: `approve DoAn bob`.

Kết quả mong đợi: `[OK] Đã chấp nhận 'bob' vào nhóm`.

**Bước 15. T2: alice mời carol.** Lệnh: `invite DoAn carol`.

Kết quả mong đợi: `[OK] Đã gửi lời mời, chờ người được mời đồng ý`.

**Bước 16. T4: carol xem lời mời.** Lệnh: `invites`.

Kết quả mong đợi: `- nhóm DoAn  mời bởi alice …`.

**Bước 17. T4: carol đồng ý.** Lệnh: `accept DoAn`.

Kết quả mong đợi: `[OK] Đã tham gia nhóm 'DoAn'`.

**Bước 18. T2: alice xem thành viên.** Lệnh: `members DoAn`.

Kết quả mong đợi: 3 dòng; alice là `truong nhom`, bob và carol là `thanh vien`, cả ba `online`.

**Bước 19. T3: bob thử quyền trưởng nhóm.** Lệnh: `requests DoAn`, rồi `kick DoAn carol`.

Kết quả mong đợi: `[LỖI 403] Chỉ trưởng nhóm mới có quyền...` cho cả hai lệnh.

**Lời dẫn:** "Hai luồng vào nhóm là *xin vào → trưởng nhóm duyệt* và *trưởng nhóm mời → người được mời đồng ý*. Mọi kiểm tra quyền nằm ở server, không phải ở client."

## Phần 3 — SV3: File, thư mục và file lớn (≈ 5 phút)

**Bước 20. T3: bob chọn nhóm làm việc.** Lệnh: `use DoAn`.

Kết quả mong đợi: dấu nhắc đổi thành `fs:bob@DoAn:/>`.

**Bước 21. T3: tạo thư mục con.** Lệnh: `mkdir BaoCao`.

Kết quả mong đợi: `[OK] Đã tạo thư mục '/BaoCao'`.

**Bước 22. T3: upload file tên tiếng Việt, có khoảng trắng.** Lệnh: `put "Báo cáo cuối kỳ.docx" BaoCao/`.

Kết quả mong đợi: `Upload ... -> [DoAn] /BaoCao/Báo cáo cuối kỳ.docx`, rồi `[OK] Upload thành công, SHA-256 khớp`.

**Bước 23. T3: upload thêm một file.** Lệnh: `put so_do_kien_truc.png`.

Kết quả mong đợi: `[OK] ...`.

**Bước 24. T3: liệt kê.** Lệnh: `ls`, rồi `ls BaoCao`.

Kết quả mong đợi: `<DIR> BaoCao/` đứng trước file, có kích thước và thời gian.

**Bước 25. T3: thành viên thử thao tác của trưởng nhóm.** Lệnh: `rm so_do_kien_truc.png`, rồi `rename so_do_kien_truc.png kien_truc.png`.

Kết quả mong đợi: `[LỖI 403]` cho cả hai lệnh.

**Bước 26. T3: thành viên được sao chép.** Lệnh: `cp so_do_kien_truc.png BaoCao`.

Kết quả mong đợi: `[OK] Đã sao chép file ... -> '/BaoCao/so_do_kien_truc.png'`.

**Bước 27. T2: alice đổi tên rồi di chuyển.** Lệnh: `use DoAn`, `rename so_do_kien_truc.png kien_truc.png`, `mv kien_truc.png BaoCao`.

Kết quả mong đợi: `[OK]` cho cả ba lệnh.

**Bước 28. T3: upload file lớn và tạm dừng.** Lệnh: `put video_lon.bin`, rồi nhấn **Ctrl+C** khi thanh tiến trình đạt ~30%.

Kết quả mong đợi: `[TẠM DỪNG] Đã tạm dừng upload, phần đã nhận được giữ lại...`.

**Bước 29. T3: upload tiếp.** Lệnh: `put video_lon.bin`.

Kết quả mong đợi: `Server đã có 4xx MB từ lần upload trước -> tiếp tục...`, sau đó `[OK] Upload thành công, SHA-256 khớp`.

**Bước 30. T2: download và tạm dừng.** Lệnh: `get video_lon.bin`, rồi nhấn **Ctrl+C** giữa chừng.

Kết quả mong đợi: `[TẠM DỪNG] Đã tải … MB, lưu trong 'video_lon.bin.part'`.

**Bước 31. T2: download tiếp.** Lệnh: `get video_lon.bin`.

Kết quả mong đợi: `Đã có … MB từ lần tải trước -> tiếp tục...`, rồi `[OK] Download thành công, SHA-256 khớp`.

**Bước 32. T5: so sánh với bản gốc.** Lệnh: `cmp demo/bob/video_lon.bin demo/alice/video_lon.bin && echo GIONG_HET`.

Kết quả mong đợi: `GIONG_HET`.

**Bước 33. T2: thao tác thư mục.** Lệnh: `cp BaoCao BaoCao_backup`, `mkdir LuuTru`, `mv BaoCao_backup LuuTru`, `ls LuuTru/BaoCao_backup`.

Kết quả mong đợi: thư mục được sao chép đệ quy với đủ 3 file.

**Bước 34. T2: xóa thư mục.** Lệnh: `rm LuuTru` (trả lời `y`), rồi `ls`.

Kết quả mong đợi: `[OK] Đã xóa thư mục '/LuuTru'`; thư mục không còn trong danh sách.

**Lời dẫn khi chờ upload:**

- "File được chia thành các frame DATA 64 KiB. Server ghi ra file `.part`, bộ nhớ server chỉ khoảng 3 MB dù file 1,5 GB."
- "Khi Ctrl+C, client gửi frame ABORT. Với download, client gửi ABORT **ngược chiều** trong lúc đang nhận dữ liệu, vì TCP là song công. Kết nối không bị đóng."
- "Lần sau, server cho biết offset đã có; hai bên băm SHA-256 toàn bộ file để kiểm tra."
- "Tốc độ khoảng 120 MB/s bị giới hạn bởi tốc độ tính SHA-256, không phải bởi mạng."

## Phần 4 — SV1 + SV2: Bảo mật, xóa thành viên, rời nhóm, log (≈ 2,5 phút)

**Bước 35. T5: client tự chế tấn công thử.** Lệnh: `python3 scripts/tan_cong_thu.py`.

Kết quả mong đợi:

- `401` khi chưa đăng nhập;
- `403` khi đọc hoặc ghi trộm nhóm, hoặc giả làm trưởng nhóm;
- `400` với `../../users.db`;
- `413` với frame khai báo 2 GiB, sau đó server đóng kết nối độc hại và `PING` trên kết nối mới vẫn trả `200`.

**Bước 36. T2: alice xóa carol khỏi nhóm.** Lệnh: `kick DoAn carol`.

Kết quả mong đợi: `[OK] Đã xóa 'carol' khỏi nhóm`.

**Bước 37. T4: carol vào lại nhóm.** Lệnh: `use DoAn`.

Kết quả mong đợi: `[LỖI 403] Bạn không phải thành viên của nhóm này`. Ý cần nói: carol mất quyền **ngay**, dù vẫn đang đăng nhập.

**Bước 38. T3: bob rời nhóm.** Lệnh: `leave DoAn`.

Kết quả mong đợi: `[OK] Đã rời nhóm 'DoAn'`.

**Bước 39. T2: kiểm tra thành viên.** Lệnh: `members`.

Kết quả mong đợi: chỉ còn alice.

**Bước 40. T5: xem log.** Lệnh: `tail -n 8 server_data/server.log`.

Kết quả mong đợi: các dòng `thời gian [IP:port] user LỆNH "tham số" -> mã thông điệp`, dòng upload có thêm `(… MB trong … s, … MB/s)`.

**Bước 41. T1: tắt server.** Nhấn Ctrl+C.

Kết quả mong đợi: `SERVER STOP ...`, server lưu dữ liệu rồi thoát.

## Phần 5 — SV3: Kiểm thử và chấm điểm tự động (≈ 1,5 phút)

**Bước 42. T5: chạy bộ chấm.** Lệnh: `python3 tests/grader.py --big-mb 128` (khoảng 30 giây).

Kết quả mong đợi: 18 dòng hạng mục, cuối cùng là `TỔNG: 30.00/30 điểm (151/151 kiểm thử đạt)`.

**Bước 43. Mở báo cáo.** Mở `BAO_CAO_CHAM_DIEM.md` để xem chi tiết từng kiểm thử.

**Lời dẫn:** "Bộ chấm là một client Python viết lại giao thức từ tài liệu. Nó thử cả các trường hợp xấu: gửi frame từng byte, 50 client đồng thời, cắt kết nối bằng RST giữa lúc upload, path traversal. Nhờ chạy client C thật với file ngẫu nhiên 900 MB, nhóm đã tìm ra một lỗi thật ở chức năng tải tiếp: thiếu `lseek`. Bộ chấm ban đầu bỏ sót lỗi này vì dữ liệu thử lặp chu kỳ 1 MiB."

---

## 7.1. Phương án dự phòng

| Sự cố | Cách xử lý |
|---|---|
| Cổng 9000 bận | Dùng `-p 9100` cho cả server và các client |
| Upload quá nhanh, không kịp Ctrl+C | Tạo file lớn hơn: `BIG_MB=3000 ./scripts/demo_setup.sh` |
| Quên mật khẩu / dữ liệu rối | Ctrl+C server, chạy lại `./scripts/demo_setup.sh`, bắt đầu lại từ Phần 1 |
| Không có thời gian chạy bộ chấm | Mở `BAO_CAO_CHAM_DIEM.md` của lần chạy trước |
| Muốn demo trên 2 máy | Server: `./fs_server -p 9000`; client máy kia: `fs_client -h <IP máy server> -p 9000`; mở cổng trên tường lửa |

## 7.2. Phiên bản rút gọn (5 phút)

Thực hiện theo thứ tự sau:

1. Bước 1, 5 (đăng nhập).
2. Bước 10, 12, 14 (tạo nhóm, xin vào, duyệt).
3. Bước 20–22 (chọn nhóm, tạo thư mục, upload).
4. Bước 25 (403).
5. Bước 28–29 (Ctrl+C rồi upload tiếp).
6. Bước 35 (tấn công thử).
7. Bước 40 (log).
8. Mở báo cáo 30/30.

## 7.3. Câu hỏi có thể gặp ngay sau demo

Xem bộ câu hỏi vấn đáp tại [4-kien-thuc-lap-trinh-mang.md](4-kien-thuc-lap-trinh-mang.md#417-câu-hỏi-vấn-đáp-thường-gặp). Các câu dễ gặp nhất:

- vì sao chọn TCP mà không phải UDP;
- `recv` trả thiếu byte thì xử lý thế nào;
- vì sao cần `SO_REUSEADDR`;
- thread-per-connection so với epoll;
- resume hoạt động ra sao;
- chống path traversal thế nào;
- mật khẩu được lưu ra sao.
