# 8. Giao diện web

Giao diện đồ họa dùng khung giao diện của dự án mẫu *Hệ thống AI kiểm thử tự động*:

- công nghệ: React 19, Vite 8, Tailwind CSS 4, icon lucide-react;
- giữ nguyên thanh bên chia nhóm mục, thanh đầu trang có breadcrumb, theme "Cát Ấm & Đất Nung";
- dùng lại các thành phần Card, PageHeader, Button, Pill, Notice, ProgressBar, Field, hàm useApi.

Chỉ giữ những mục ứng với tính năng của ứng dụng. Các phần riêng của dự án mẫu đã bỏ: AI, thiết bị, test case, chọn theme màu.

## 8.1. Kiến trúc

```
trình duyệt ──HTTP /api──> gui/gateway.py ──TCP, frame TLV FileShare/1.0──> fs_server
```

Trình duyệt không mở được kết nối TCP thô, nên `gui/gateway.py` làm **cầu nối**. Cầu nối viết bằng Python, chỉ dùng thư viện chuẩn, theo đúng cách dự án mẫu dùng "core" Python phía sau giao diện.

| Điểm | Cách làm |
|---|---|
| Phiên | Mỗi người đăng nhập trên trình duyệt ứng với **một kết nối TCP** tới server, giống `fs_client`. Cookie `fs_session` (HttpOnly) trỏ tới kết nối đó. |
| Tuần tự | Giao thức là hỏi–đáp nên mỗi kết nối có một khóa. Trong lúc truyền file, lệnh khác nhận HTTP 409 "đang bận". |
| Lệnh thường | `POST /api/cmd {cmd, args}` gửi đúng một frame REQ và trả nguyên RES: mã, thông điệp, các dòng. Chỉ nhận 22 lệnh không truyền dữ liệu; tham số không được chứa ký tự xuống dòng. |
| Đăng nhập | `/api/register`, `/api/login`, `/api/logout` mở hoặc đóng kết nối TCP. Lời chào 503 (server quá tải) được báo lại cho người dùng. |
| UPLOAD | Hai bước. Bước 1, `/api/upload/start` gửi UPLOAD và trả `150 READY` kèm offset. Bước 2, `/api/upload/data` nhận cả file: cầu nối băm phần `[0, offset)` mà server đã có, gửi phần còn lại thành các frame DATA 64 KiB, rồi gửi END kèm SHA-256. |
| Tạm dừng upload | Giao diện hủy yêu cầu HTTP và gọi `/api/transfer/cancel`. Cầu nối gửi ABORT; server trả 499 và giữ file `.part`. Lần sau server trả offset để gửi tiếp. |
| DOWNLOAD | Header `Range: bytes=N-` của trình duyệt đổi thành offset của lệnh DOWNLOAD, trả về HTTP 206. ETag lấy từ kích thước và thời điểm sửa (LIST thư mục cha), nhờ đó nút "Tiếp tục" của trình duyệt tải tiếp đúng file. |
| Dừng download | Cầu nối gửi **ABORT ngược chiều** trong lúc đang nhận DATA (TCP song công), bỏ qua các DATA còn trên đường tới khi gặp ABORT, nên kết nối dùng tiếp được. |
| Mất kết nối | Lỗi socket tới server thì cầu nối hủy phiên và trả HTTP 401 `lost`. Giao diện quay về màn đăng nhập kèm lý do. |
| Bảo mật | Mặc định cầu nối chỉ lắng nghe `127.0.0.1`. Cookie đặt SameSite=Strict. Đường truyền tới server vẫn dạng rõ như giao thức (chưa có TLS). |

## 8.2. Chạy

```bash
make
```

```bash
./fs_server -p 9000
```

Mở terminal khác và chạy cầu nối:

```bash
python3 gui/gateway.py --port 8100 --server 127.0.0.1:9000
```

Mở trình duyệt tại `http://127.0.0.1:8100`. Cầu nối phục vụ luôn bản build có sẵn trong `gui/dist`, nên không cần Node.js để chạy.

Khi muốn sửa giao diện:

```bash
cd gui && npm install && npm run dev
```

Lệnh này chạy bản dev tại `http://localhost:3100`, chuyển `/api` tới cầu nối. Build lại bằng `npm run build`.

Muốn thử hai người dùng trên cùng một máy, mở hai địa chỉ `127.0.0.1:8100` và `localhost:8100`, vì hai địa chỉ này có cookie riêng. Hoặc dùng hai trình duyệt khác nhau.

## 8.3. Các màn hình

| Mục trên thanh bên | Nội dung |
|---|---|
| (trước khi vào) Đăng nhập / Đăng ký | Máy chủ (host:cổng), tài khoản, mật khẩu; đăng ký có ô nhập lại mật khẩu |
| Danh sách nhóm | Mọi nhóm kèm trưởng nhóm, số thành viên, ngày tạo, vai trò của bạn. Nút Tạo nhóm, Xin vào nhóm, Tệp, Thành viên, Xem lời mời. |
| Lời mời | Lời mời gửi tới bạn (có số đếm trên thanh bên), Đồng ý / Từ chối |
| Tệp và thư mục | Chọn nhóm, đường dẫn dạng breadcrumb, bảng tên / kích thước / thời điểm sửa. Tạo thư mục, Tải file lên, Tải xuống, Sao chép; trưởng nhóm thêm Đổi tên, Di chuyển, Xóa. Bộ chọn thư mục đích cho Sao chép / Di chuyển. |
| Thành viên | Thành viên, vai trò, thời điểm tham gia, trực tuyến / ngoại tuyến; Rời nhóm. Trưởng nhóm thêm Xóa khỏi nhóm, Yêu cầu tham gia (Đồng ý / Từ chối), Mời thành viên. |
| Tài khoản | Thông tin phiên (WHOAMI), Kiểm tra kết nối (PING kèm thời gian khứ hồi), Đổi mật khẩu |
| Thẻ tiến độ (góc phải dưới) | Upload: tiến độ, tốc độ, Tạm dừng / Tiếp tục. Download: tiến độ, Dừng. |

## 8.4. Đối chiếu tính năng

Mỗi lệnh của giao thức và mỗi yêu cầu của đề đều có đúng một chỗ trên giao diện. Không có mục nào nằm ngoài danh sách này.

| # | Lệnh / yêu cầu | Thành phần giao diện | Kiểm tra trên trình duyệt | Kiểm thử tự động (cầu nối) |
|---|---|---|---|---|
| 1 | REGISTER | Đăng ký | Đăng ký alice thành công, chuyển sang Đăng nhập | Đăng ký đúng, trùng tên → 409 |
| 2 | LOGIN | Đăng nhập | Sai mật khẩu hiện "[401] Sai tên đăng nhập hoặc mật khẩu"; đúng thì vào ứng dụng | 401, 200 + cookie, đăng nhập chồng phiên → 409 |
| 3 | LOGOUT | Nút Đăng xuất | Về màn đăng nhập, không báo lỗi | Xóa cookie, đăng nhập lại được |
| 4 | WHOAMI | Tài khoản › Phiên đăng nhập | Hiện tài khoản, mã phiên, địa chỉ server thấy, giờ đăng nhập, thời gian trực tuyến | Có |
| 5 | PASSWD | Tài khoản › Đổi mật khẩu | Sai mật khẩu cũ → "Mật khẩu cũ không đúng"; đúng → thành công | 401, 200 |
| 6 | PING | Tài khoản › Kiểm tra kết nối | "PONG · khứ hồi 0,137 ms" | Có |
| 7 | GROUP_CREATE | Danh sách nhóm › Tạo nhóm | Tạo DoAn, vai trò "Trưởng nhóm" | Có |
| 8 | GROUP_LIST | Danh sách nhóm | Hiện đủ 5 vai trò: Trưởng nhóm, Thành viên, Đã xin vào, Được mời, Chưa tham gia | Vai trò none / requested |
| 9 | JOIN_REQUEST | Danh sách nhóm › Xin vào nhóm | bob xin vào, vai trò đổi thành "Đã xin vào, chờ duyệt" | Có |
| 10 | REQUEST_LIST / APPROVE / REJECT | Thành viên › Yêu cầu tham gia (chỉ trưởng nhóm) | alice thấy bob, Đồng ý → bob thành thành viên | Thành viên gọi → 403 |
| 11 | INVITE | Thành viên › Mời thành viên (chỉ trưởng nhóm) | Mời carol: "Đã gửi lời mời…" | Có |
| 12 | INVITE_LIST / ACCEPT / DECLINE | Lời mời (có số đếm) | carol thấy lời mời của alice, Đồng ý → số đếm mất, có nút "Mở tệp của nhóm" | Có |
| 13 | MEMBER_LIST | Thành viên | Vai trò, giờ tham gia, trực tuyến / ngoại tuyến (bob sau khi đăng xuất: Ngoại tuyến) | 3 người, đều trực tuyến |
| 14 | KICK | Thành viên › Xóa khỏi nhóm (có xác nhận) | Xóa bob: "Đã xóa 'bob' khỏi nhóm" | Người bị xóa LIST → 403 |
| 15 | LEAVE | Thành viên › Rời nhóm (có xác nhận) | carol rời nhóm, về Danh sách nhóm kèm "Đã rời nhóm 'DoAn'" | Có |
| 16 | LIST | Tệp và thư mục (bảng + breadcrumb) | Thư mục trước, kích thước, giờ sửa; mở thư mục, quay lại bằng breadcrumb | Có |
| 17 | MKDIR | Tạo thư mục | Tạo BaoCao, LuuTru | Có |
| 18 | UPLOAD | Tải file lên | File tên tiếng Việt "Báo cáo.txt", 300 MB và 800 MB: "Upload thành công, SHA-256 khớp" | 2 bước, trùng tên → 409 |
| 19 | UPLOAD tạm dừng / tiếp tục | Thẻ tiến độ › Tạm dừng / Tiếp tục | Dừng ở 153 MB → server log 499, giữ `.part`; Tiếp tục → "Server đã có 153,4 MB từ lần trước…" → hoàn tất, SHA-256 khớp | Ngắt giữa chừng → ABORT; gửi lại → offset > 0; Dừng trước khi có dữ liệu → ABORT ngay |
| 20 | DOWNLOAD | Nút Tải xuống | Thẻ tiến độ chạy (98 MB / 800 MB), các thao tác khác tạm khóa | Nội dung khớp, ETag, tên file UTF-8 |
| 21 | DOWNLOAD dừng / tải tiếp | Thẻ tiến độ › Dừng; "Tiếp tục" của trình duyệt | Dừng → server log "499 Client tạm dừng tải tại byte 226230272/838860800" | Range → 206 từ offset, If-Range sai → 200 từ đầu, Dừng → luồng bị cắt, kết nối vẫn dùng được |
| 22 | COPY | Biểu tượng Sao chép + bộ chọn thư mục | Sao chép thư mục TaiLieu vào LuuTru (đệ quy) | Thành viên sao chép được |
| 23 | RENAME | Đổi tên (chỉ trưởng nhóm) | Đổi tên file và thư mục BaoCao → TaiLieu | Thành viên → 403 |
| 24 | MOVE | Di chuyển + bộ chọn thư mục (chỉ trưởng nhóm) | Di chuyển file vào TaiLieu | Có |
| 25 | DELETE | Xóa (chỉ trưởng nhóm, có xác nhận) | Xóa thư mục LuuTru và nội dung | Có |
| 26 | Phân quyền trên giao diện | Thành viên không thấy Đổi tên / Di chuyển / Xóa, Yêu cầu tham gia, Mời, Xóa khỏi nhóm | bob, carol (thành viên) chỉ thấy Tải xuống, Sao chép | Server vẫn chặn (403) nếu gọi thẳng API |
| 27 | Mất kết nối | Màn đăng nhập kèm lý do | Tắt fs_server → "Mất kết nối tới server: Server đã đóng kết nối" | Server tắt → HTTP 401 lost |

Chạy kiểm thử tự động của cầu nối (cần đã `make`):

```bash
python3 gui/test_gateway.py
```

Kết quả lần chạy gần nhất: **54/54 kiểm thử đạt**.

## 8.5. Giới hạn

- Tải tiếp file đang download dùng nút "Tiếp tục" trong danh sách tải xuống của trình duyệt (cầu nối hỗ trợ `Range`). Trang web không tự ghi nối vào file trên máy người dùng.
- Mỗi tài khoản chỉ một phiên (quy tắc của server), nên một tài khoản không mở được ở hai trình duyệt cùng lúc.
- Một kết nối truyền một file tại một thời điểm. Trong lúc truyền, các thao tác khác tạm khóa.
- Mật khẩu đi từ trình duyệt tới cầu nối qua HTTP trên máy cục bộ, rồi tới server dạng rõ như giao thức gốc. Hướng phát triển: TLS.
