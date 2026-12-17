# 1. Tổng quan và phân tích yêu cầu

## 1.1. Đề bài

**Đề tài 5 – Xây dựng ứng dụng chia sẻ file** (sheet *User-Defined Protocol*, nhóm 3 sinh viên).

Ứng dụng có các chức năng:

- Đăng ký tài khoản mới; đăng nhập vào tài khoản để sử dụng.
- Người dùng tạo nhóm chia sẻ hoặc xin tham gia một nhóm. Người tạo nhóm có quyền trưởng nhóm.
- Mỗi nhóm có một thư mục riêng, chứa các file được chia sẻ trong nhóm.
- Thành viên bất kỳ trong nhóm có thể upload file, tạo thư mục con trong thư mục của nhóm.
- Chỉ trưởng nhóm có quyền xóa file/thư mục con, đổi tên file/thư mục.
- Upload file, download file.

Vì đề nằm trong sheet *User-Defined Protocol*, nhóm **phải tự thiết kế giao thức tầng ứng dụng** trên socket. Không dùng FTP, HTTP hay thư viện truyền file có sẵn.

## 1.2. Thang điểm (30 điểm)

| # | Hạng mục | Điểm |
|---|---|---:|
| 1 | Xử lý truyền dòng | 1 |
| 2 | Cài đặt cơ chế vào/ra socket trên server | 2 |
| 3 | Đăng ký và quản lý tài khoản | 2 |
| 4 | Đăng nhập và quản lý phiên | 2 |
| 5 | Kiểm soát quyền truy cập | 2 |
| 6 | Tạo nhóm chia sẻ | 1 |
| 7 | Liệt kê danh sách nhóm | 1 |
| 8 | Liệt kê danh sách thành viên trong nhóm | 1 |
| 9 | Yêu cầu tham gia một nhóm và phê duyệt | 2 |
| 10 | Mời tham gia vào nhóm và phê duyệt | 2 |
| 11 | Rời nhóm | 1 |
| 12 | Xóa thành viên khỏi nhóm | 1 |
| 13 | Liệt kê nội dung thư mục | 2 |
| 14 | Upload/Download file | 2 |
| 15 | Xử lý file có kích thước lớn bất kỳ | 2 |
| 16 | Thao tác với file (sửa tên, xóa, copy, di chuyển) | 2 |
| 17 | Thao tác với thư mục (tạo, sửa tên, xóa, copy, di chuyển) | 3 |
| 18 | Ghi log hoạt động | 1 |

Thang điểm chi tiết hơn phần mô tả. Thang điểm có thêm các mục: mời vào nhóm, rời nhóm, xóa thành viên, copy/di chuyển, ghi log, file lớn. Dự án coi **thang điểm là danh sách yêu cầu chính thức**.

## 1.3. Công nghệ

| Thành phần | Lựa chọn | Lý do |
|---|---|---|
| Ngôn ngữ | C (chuẩn `gnu11`) | Làm việc trực tiếp với BSD socket API, thấy rõ từng bước lập trình mạng |
| Giao vận | TCP (`SOCK_STREAM`) | Truyền file cần tin cậy, đúng thứ tự |
| Đồng thời | POSIX threads, mỗi kết nối một luồng | Đơn giản, dễ giải thích, xử lý tốt việc truyền file dài |
| Lưu trữ | File văn bản trong RAM, ghi kiểu nguyên tử | Không phụ thuộc thư viện ngoài, dễ đọc khi demo |
| Toàn vẹn dữ liệu | SHA-256 (tự hiện thực) | Kiểm tra file sau khi truyền; băm mật khẩu |
| Nền tảng | macOS và Linux (POSIX) | Đã chạy và kiểm thử trên macOS arm64. Mã chỉ dùng API POSIX nhưng **chưa biên dịch thử trên Linux**. |
| Kiểm thử | Python 3 (thư viện chuẩn) | Client độc lập để chấm điểm tự động |

Không dùng thư viện ngoài: chỉ cần `cc`, `make`, `python3`.

## 1.4. Các quy ước thiết kế cho những điểm đề bài chưa nói rõ

Đề bài để ngỏ một số chỗ, nên nhóm tự chọn cách xử lý dưới đây. Nên trao đổi lại với giáo viên.

| Vấn đề | Quy ước của dự án | Lý do |
|---|---|---|
| Ai được **copy** file/thư mục? | Mọi thành viên | Copy không làm mất dữ liệu, tương tự upload |
| Ai được **di chuyển** file/thư mục? | Chỉ trưởng nhóm | Di chuyển làm biến mất bản gốc, tương đương xóa + tạo |
| Upload trùng tên file đã có? | Từ chối (409), không ghi đè | Ghi đè thực chất là xóa, mà chỉ trưởng nhóm được xóa |
| Ai được **mời** người khác? | Chỉ trưởng nhóm | Trưởng nhóm quản lý thành viên |
| Trưởng nhóm rời nhóm? | Quyền trưởng nhóm chuyển cho thành viên tham gia sớm nhất. Nếu là thành viên duy nhất thì không được rời (409). | Nhóm luôn có người quản lý, không xóa dữ liệu ngoài ý muốn |
| Đăng nhập cùng tài khoản từ hai nơi? | Từ chối phiên thứ hai (409) | Mỗi tài khoản một phiên, dễ quản lý |
| Đã được mời mà lại xin vào? | Báo 409 và hướng dẫn chấp nhận lời mời | Tránh hai luồng duyệt chồng nhau |
| Tên file bắt đầu bằng "." | Không cho phép | Chặn `.`, `..` (path traversal) và file ẩn |
| Xem yêu cầu tham gia | Chỉ trưởng nhóm | Thông tin quản trị |

## 1.5. Bảng truy vết: yêu cầu → hiện thực → kiểm thử

| # | Hạng mục | Lệnh giao thức | Hiện thực chính (server) | Kiểm thử tự động |
|---|---|---|---|---|
| 1 | Truyền dòng | (mọi frame) | `common/net.c`: `send_all`, `recv_all`, `send_frame`, `recv_frame` | 9 kiểm thử: chia nhỏ từng byte, gộp 3 frame, phản hồi > 64 KiB, frame 2 GiB… |
| 2 | Vào/ra socket | – | `server/main.c` (poll + accept + pthread), `handlers.c: client_thread` | 7 kiểm thử: 50 client đồng thời, client "treo", RST, rò rỉ fd, giới hạn kết nối, idle timeout, tắt êm |
| 3 | Tài khoản | `REGISTER`, `PASSWD` | `h_register`, `h_passwd`, `hash_password` | 10 kiểm thử |
| 4 | Đăng nhập, phiên | `LOGIN`, `LOGOUT`, `WHOAMI` | `h_login`, `h_logout`, bảng phiên trong `db.c` | 10 kiểm thử |
| 5 | Quyền truy cập | (mọi lệnh nhóm/file) | `check_group_locked`, `need_group`, `need_path`, `normalize_path` | 7 kiểm thử |
| 6 | Tạo nhóm | `GROUP_CREATE` | `h_group_create` | 7 kiểm thử |
| 7 | Liệt kê nhóm | `GROUP_LIST` | `h_group_list` | 4 kiểm thử |
| 8 | Liệt kê thành viên | `MEMBER_LIST` | `h_member_list` | 5 kiểm thử |
| 9 | Xin vào + duyệt | `JOIN_REQUEST`, `REQUEST_LIST`, `REQUEST_APPROVE`, `REQUEST_REJECT` | `h_join_request`, `request_decide` | 12 kiểm thử |
| 10 | Mời + duyệt | `INVITE`, `INVITE_LIST`, `INVITE_ACCEPT`, `INVITE_DECLINE` | `h_invite`, `invite_decide` | 10 kiểm thử |
| 11 | Rời nhóm | `LEAVE` | `h_leave` | 5 kiểm thử |
| 12 | Xóa thành viên | `KICK` | `h_kick` | 5 kiểm thử |
| 13 | Liệt kê thư mục | `LIST` | `h_list`, `fs_list` | 10 kiểm thử |
| 14 | Upload/Download | `UPLOAD`, `DOWNLOAD` | `h_upload`, `h_download` | 13 kiểm thử |
| 15 | File lớn | `UPLOAD`/`DOWNLOAD` + offset, `ABORT` | truyền theo khối, `.part`, `flock`, `fstatvfs`, SHA-256 | 12 kiểm thử (file 1 GiB, resume, khai báo 5 GiB…) |
| 16 | Thao tác file | `RENAME`, `DELETE`, `COPY`, `MOVE` | `h_rename`, `h_delete`, `copy_or_move` | 8 kiểm thử |
| 17 | Thao tác thư mục | `MKDIR`, `RENAME`, `DELETE`, `COPY`, `MOVE` | `h_mkdir`, `fs_rm_rf`, `fs_copy_rec`, `resolve_dst` | 10 kiểm thử |
| 18 | Ghi log | – | `server/log.c`, `log_request` | 7 kiểm thử |

Kết quả chạy bộ chấm tự động nằm trong [BAO_CAO_CHAM_DIEM.md](../BAO_CAO_CHAM_DIEM.md).

## 1.6. Gợi ý phân công cho nhóm 3 sinh viên

| Sinh viên | Phần phụ trách | Hạng mục | Điểm |
|---|---|---|---:|
| SV1 | Tầng mạng và phiên: framing, server I/O, tài khoản, đăng nhập, phân quyền | 1, 2, 3, 4, 5 | 9 |
| SV2 | Quản lý nhóm và log: tạo/liệt kê nhóm, thành viên, xin vào, mời, rời, xóa, ghi log | 6–12, 18 | 10 |
| SV3 | File và thư mục: liệt kê, upload/download, file lớn, thao tác file/thư mục | 13–17 | 11 |

Mỗi người nên đọc kỹ [4-kien-thuc-lap-trinh-mang.md](4-kien-thuc-lap-trinh-mang.md), vì phần vấn đáp thường hỏi chéo.
