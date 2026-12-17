# Báo cáo chấm điểm tự động - Đề tài 5: Xây dựng ứng dụng chia sẻ file

- Thời điểm chạy: 2026-12-17 12:11:46, thời gian chạy 37.6 giây
- Môi trường: Darwin arm64, Apple clang version 15.0.0 (clang-1500.3.9.4), Python 3.11.16
- Lệnh: `python3 tests/grader.py --big-mb 1024`
- Cách chấm: mỗi hạng mục trong thang điểm của đề được ánh xạ tới một nhóm kiểm thử tự động. Điểm hạng mục = điểm tối đa × (số kiểm thử đạt / tổng số kiểm thử của hạng mục). Bộ chấm dùng một client Python độc lập tự hiện thực giao thức theo tài liệu (không dùng lại mã C), cộng thêm kịch bản đầu-cuối chạy client C `fs_client`.

## Tổng kết: **30.00 / 30 điểm** - 151/151 kiểm thử đạt

| # | Hạng mục (theo thang điểm của đề) | Điểm tối đa | Kiểm thử đạt | Điểm đạt |
|---|---|---:|---:|---:|
| 1 | Xử lý truyền dòng | 1 | 9/9 | 1.00 |
| 2 | Cài đặt cơ chế vào/ra socket trên server | 2 | 7/7 | 2.00 |
| 3 | Đăng ký và quản lý tài khoản | 2 | 10/10 | 2.00 |
| 4 | Đăng nhập và quản lý phiên | 2 | 10/10 | 2.00 |
| 5 | Kiểm soát quyền truy cập | 2 | 7/7 | 2.00 |
| 6 | Tạo nhóm chia sẻ | 1 | 7/7 | 1.00 |
| 7 | Liệt kê danh sách nhóm | 1 | 4/4 | 1.00 |
| 8 | Liệt kê danh sách thành viên trong nhóm | 1 | 5/5 | 1.00 |
| 9 | Yêu cầu tham gia một nhóm và phê duyệt | 2 | 12/12 | 2.00 |
| 10 | Mời tham gia vào nhóm và phê duyệt | 2 | 10/10 | 2.00 |
| 11 | Rời nhóm | 1 | 5/5 | 1.00 |
| 12 | Xóa thành viên khỏi nhóm | 1 | 5/5 | 1.00 |
| 13 | Liệt kê nội dung thư mục | 2 | 10/10 | 2.00 |
| 14 | Upload/Download file | 2 | 13/13 | 2.00 |
| 15 | Xử lý file có kích thước lớn bất kỳ | 2 | 12/12 | 2.00 |
| 16 | Thao tác với file (sửa tên, xóa, copy, di chuyển) | 2 | 8/8 | 2.00 |
| 17 | Thao tác với thư mục (tạo, sửa tên, xóa, copy, di chuyển) | 3 | 10/10 | 3.00 |
| 18 | Ghi log hoạt động | 1 | 7/7 | 1.00 |
| | **Tổng** | **30** | **151/151** | **30.00** |

## Số liệu đo được

| Chỉ số | Giá trị |
|---|---|
| Độ trễ khứ hồi PING trung bình (loopback, 300 lần) | 0.087 ms |
| Upload 1024 MB (loopback, gồm tính SHA-256) | 8.89 s, 115 MB/s |
| RSS server trước / tối đa trong lúc upload file lớn | 2.9 MB / 2.9 MB |
| Download 1024 MB (loopback, gồm tính SHA-256) | 8.71 s, 118 MB/s |
| 50 client đồng thời hoàn tất | 0.24 s |
| Kết nối qua IPv6 (::1) tới socket dual-stack | được |

## Chi tiết từng hạng mục

### 1. Xử lý truyền dòng - 1.00/1 điểm (9/9 kiểm thử)

- ✅ Server gửi lời chào dạng frame RES ngay khi client kết nối (200 FileShare/1.0)
- ✅ Frame bị chia nhỏ thành 9 lần send (mỗi lần 1 byte) vẫn được ghép đúng
- ✅ 3 frame gộp chung một lần send được tách đúng thành 3 yêu cầu/3 phản hồi
- ✅ Độ trễ yêu cầu/phản hồi thấp nhờ TCP_NODELAY + gửi header & payload bằng 1 lần sendmsg (0.087 ms)
- ✅ Lệnh không xác định trả 400 nhưng kết nối vẫn dùng tiếp được
- ✅ Phản hồi 90 KiB (> 64 KiB, cần nhiều lần recv) được nhận trọn vẹn: đủ 1500 dòng
- ✅ Frame khai báo Length = 2 GiB bị từ chối (413) và đóng kết nối, không cấp phát bộ nhớ
- ✅ Frame có Type không hợp lệ bị từ chối (400) và đóng kết nối
- ✅ Frame DATA gửi ngoài phiên truyền file bị coi là sai giao thức (400)

### 2. Cài đặt cơ chế vào/ra socket trên server - 2.00/2 điểm (7/7 kiểm thử)

- ✅ 50 client đồng thời (đăng ký, đăng nhập, tạo nhóm, upload + download 256 KB) đều thành công
- ✅ Client "treo" giữa chừng một frame không chặn client khác (PING 0.06 ms)
- ✅ Client ngắt đột ngột (RST) khi đang upload: server không sập, phiên được dọn, đăng nhập lại được
- ✅ 200 lần kết nối/ngắt liên tiếp (FIN và RST) không rò rỉ file descriptor (11 -> 11)
- ✅ Giới hạn số kết nối đồng thời: với -m 3, kết nối thứ 4 nhận 503 và bị đóng
- ✅ Kết nối không hoạt động bị server đóng sau idle timeout (SO_RCVTIMEO = 2s, thực tế 2.0s)
- ✅ Tắt server êm bằng SIGINT: đóng socket lắng nghe, lưu dữ liệu, mã thoát 0

### 3. Đăng ký và quản lý tài khoản - 2.00/2 điểm (10/10 kiểm thử)

- ✅ Đăng ký tài khoản mới hợp lệ
- ✅ Đăng ký thêm 7 tài khoản khác
- ✅ Đăng ký trùng tên bị từ chối (409)
- ✅ Tên tài khoản không hợp lệ ("a", "ten co dau cach!") bị từ chối (400)
- ✅ Mật khẩu quá ngắn bị từ chối (400)
- ✅ Mật khẩu không lưu dạng rõ: users.db chỉ chứa salt (16 byte) + SHA-256 (32 byte)
- ✅ Đổi mật khẩu khi nhập sai mật khẩu cũ bị từ chối (401)
- ✅ Đổi mật khẩu thành công
- ✅ Sau khi đổi: mật khẩu cũ không đăng nhập được, mật khẩu mới thì được
- ✅ Tài khoản (cả mật khẩu đã đổi) được lưu bền vững sau khi khởi động lại server

### 4. Đăng nhập và quản lý phiên - 2.00/2 điểm (10/10 kiểm thử)

- ✅ Chưa đăng nhập thì không dùng được chức năng (401)
- ✅ Sai mật khẩu bị từ chối (401)
- ✅ Đăng nhập đúng trả 200 kèm mã phiên ngẫu nhiên 64 bit
- ✅ WHOAMI trả đúng tài khoản, mã phiên, địa chỉ IP:port của client
- ✅ Đăng nhập trùng tài khoản từ kết nối khác bị từ chối (409)
- ✅ Đăng nhập lần 2 trên cùng kết nối bị từ chối (409)
- ✅ LOGOUT hủy phiên: lệnh sau đó bị 401
- ✅ Sau LOGOUT, tài khoản đăng nhập lại được từ kết nối khác
- ✅ Client ngắt kết nối -> server tự hủy phiên (đăng nhập lại được sau 0.01s)
- ✅ Sai mật khẩu 5 lần liên tiếp -> tài khoản bị tạm khóa (423) kể cả khi nhập đúng

### 5. Kiểm soát quyền truy cập - 2.00/2 điểm (7/7 kiểm thử)

- ✅ Người ngoài nhóm: LIST / DOWNLOAD / UPLOAD / MKDIR / MEMBER_LIST / COPY đều bị 403
- ✅ Thành viên được phép: LIST, MKDIR, UPLOAD, DOWNLOAD, COPY
- ✅ Thành viên KHÔNG được: DELETE / RENAME / MOVE (403) - chỉ trưởng nhóm
- ✅ Thành viên KHÔNG được quản lý nhóm: xem/duyệt yêu cầu, mời, xóa thành viên (403)
- ✅ Chặn path traversal: "..", "../..", tên ẩn, "\", ký tự điều khiển (400)
- ✅ Thành viên nhóm này không truy cập được nhóm khác (403)
- ✅ Kết nối chưa đăng nhập không truy cập được file (401)

### 6. Tạo nhóm chia sẻ - 1.00/1 điểm (7/7 kiểm thử)

- ✅ Tạo nhóm mới thành công
- ✅ Tên nhóm trùng bị từ chối (409)
- ✅ Tên nhóm không hợp lệ bị từ chối (400)
- ✅ Người tạo nhóm là trưởng nhóm
- ✅ Mỗi nhóm có thư mục riêng trên server (server_data/groups/<id>)
- ✅ Người tạo truy cập được ngay thư mục của nhóm (rỗng)
- ✅ Nhóm, trưởng nhóm, thành viên được lưu bền vững sau khi khởi động lại server

### 7. Liệt kê danh sách nhóm - 1.00/1 điểm (4/4 kiểm thử)

- ✅ Liệt kê được tất cả các nhóm trên hệ thống
- ✅ Mỗi nhóm có tên trưởng nhóm và số thành viên chính xác
- ✅ Hiển thị vai trò của người xem với từng nhóm (member / none)
- ✅ Trạng thái "đã xin vào" / "được mời" / "trưởng nhóm" được cập nhật đúng

### 8. Liệt kê danh sách thành viên trong nhóm - 1.00/1 điểm (5/5 kiểm thử)

- ✅ Liệt kê đầy đủ thành viên của nhóm
- ✅ Phân biệt trưởng nhóm / thành viên; trưởng nhóm đứng đầu danh sách
- ✅ Có thời điểm tham gia và trạng thái online/offline theo phiên đăng nhập
- ✅ Người ngoài nhóm không xem được danh sách thành viên (403)
- ✅ Nhóm không tồn tại -> 404

### 9. Yêu cầu tham gia một nhóm và phê duyệt - 2.00/2 điểm (12/12 kiểm thử)

- ✅ Gửi yêu cầu tham gia nhóm
- ✅ Gửi trùng yêu cầu bị từ chối (409)
- ✅ Xin vào nhóm không tồn tại -> 404
- ✅ Đang chờ duyệt thì chưa truy cập được thư mục nhóm (403)
- ✅ Trưởng nhóm xem được danh sách yêu cầu đang chờ
- ✅ Trưởng nhóm phê duyệt yêu cầu
- ✅ Sau khi được duyệt: trở thành thành viên, truy cập được thư mục nhóm
- ✅ Trưởng nhóm từ chối yêu cầu
- ✅ Bị từ chối thì không trở thành thành viên (403)
- ✅ Duyệt một yêu cầu không tồn tại -> 404
- ✅ Đã là thành viên thì không xin vào lại được (409)
- ✅ Thành viên thường không được xem/phê duyệt yêu cầu (403)

### 10. Mời tham gia vào nhóm và phê duyệt - 2.00/2 điểm (10/10 kiểm thử)

- ✅ Trưởng nhóm gửi lời mời
- ✅ Mời trùng bị từ chối (409)
- ✅ Người được mời thấy lời mời (tên nhóm + người mời)
- ✅ Chưa đồng ý thì chưa truy cập được (403)
- ✅ Người được mời đồng ý -> trở thành thành viên
- ✅ Người được mời từ chối -> không trở thành thành viên
- ✅ Đồng ý một lời mời không tồn tại -> 404
- ✅ Mời người dùng không tồn tại -> 404
- ✅ Mời người đã là thành viên -> 409
- ✅ Thành viên thường không được mời người khác (403)

### 11. Rời nhóm - 1.00/1 điểm (5/5 kiểm thử)

- ✅ Thành viên rời nhóm -> không còn trong danh sách, mất quyền truy cập
- ✅ Người ngoài nhóm không thể rời nhóm (403)
- ✅ Trưởng nhóm là thành viên duy nhất -> không được rời (409)
- ✅ Trưởng nhóm rời nhóm -> quyền trưởng nhóm chuyển cho thành viên tham gia sớm nhất
- ✅ Trưởng nhóm mới có đầy đủ quyền quản trị (xóa file, xóa thành viên)

### 12. Xóa thành viên khỏi nhóm - 1.00/1 điểm (5/5 kiểm thử)

- ✅ Trưởng nhóm xóa thành viên khỏi nhóm
- ✅ Thành viên bị xóa mất quyền truy cập NGAY LẬP TỨC dù vẫn đang đăng nhập (403)
- ✅ Không thể tự xóa chính mình (400)
- ✅ Xóa người không phải thành viên -> 404
- ✅ Thành viên thường không được xóa người khác (403)

### 13. Liệt kê nội dung thư mục - 2.00/2 điểm (10/10 kiểm thử)

- ✅ Thành viên liệt kê được thư mục gốc của nhóm
- ✅ Phân biệt thư mục (D) / file (F); thư mục xếp trước, sắp theo tên
- ✅ Hiển thị đúng kích thước và thời gian sửa đổi
- ✅ Liệt kê thư mục con
- ✅ Đường dẫn được chuẩn hóa ("/TaiLieu/", "TaiLieu//")
- ✅ Thư mục không tồn tại -> 404
- ✅ LIST trên một file -> 400
- ✅ Thư mục rỗng trả danh sách rỗng
- ✅ Client C hiển thị danh sách thư mục (ls) với kích thước, thời gian, thư mục con
- ✅ Nội dung thư mục còn nguyên sau khi khởi động lại server

### 14. Upload/Download file - 2.00/2 điểm (13/13 kiểm thử)

- ✅ Thành viên upload file văn bản
- ✅ Download lại đúng từng byte, SHA-256 khớp
- ✅ File nhị phân 5 MB lưu trên server giống hệt bản gốc
- ✅ Thành viên khác download file 5 MB, dữ liệu giống hệt
- ✅ File rỗng (0 byte) upload/download được
- ✅ Tên file tiếng Việt có dấu, khoảng trắng, ngoặc (UTF-8)
- ✅ Upload trùng tên file đã có bị từ chối (409) - không ghi đè dữ liệu của người khác
- ✅ Upload vào thư mục không tồn tại -> 404
- ✅ Download file không tồn tại -> 404; download một thư mục -> 400
- ✅ Checksum SHA-256 sai ở cuối phiên upload -> 422 và file KHÔNG được lưu
- ✅ Gửi nhiều dữ liệu hơn kích thước khai báo -> 400, đóng kết nối, không lưu file
- ✅ Client C (fs_client): put rồi get qua dòng lệnh, file tải về giống hệt bản gốc (so sánh từng byte)
- ✅ Client C: "put file thu_muc/" và "get file thu_muc_cục_bộ" đặt file vào trong thư mục, giữ nguyên tên

### 15. Xử lý file có kích thước lớn bất kỳ - 2.00/2 điểm (12/12 kiểm thử)

- ✅ Upload file 1024 MB theo từng khối 64 KiB, SHA-256 hai đầu khớp
- ✅ Bộ nhớ server không phụ thuộc kích thước file (RSS tối đa 2.9 MB < 64 MB)
- ✅ Download file 1024 MB, SHA-256 khớp với bản gốc
- ✅ Tạm dừng upload (gửi ABORT) -> server trả 499 và giữ lại 20 MB đã nhận
- ✅ Upload lại -> server báo offset = 20 MB, chỉ gửi phần còn lại; SHA-256 toàn file khớp
- ✅ Mất kết nối đột ngột (RST) ở 30 MB -> kết nối lại, tiếp tục từ offset 29.8 MB, file toàn vẹn
- ✅ Download tiếp từ offset 10 MB: chỉ nhận phần còn lại, SHA-256 toàn file khớp
- ✅ Tạm dừng download: client gửi ABORT ngược chiều khi đang nhận (TCP song công) -> server dừng, kết nối dùng tiếp được
- ✅ Kích thước > 4 GiB (khai báo 5 GiB) được xử lý bằng số nguyên 64 bit: nhận, tạm dừng, resume đúng offset 8 MB
- ✅ Khai báo kích thước vượt dung lượng đĩa trống -> 507 ngay từ đầu (không nhận dữ liệu thừa)
- ✅ Client C: Ctrl+C khi đang upload -> gửi ABORT, tạm dừng; chạy lại "put" -> tiếp tục từ chỗ dừng, SHA-256 khớp
- ✅ Client C: Ctrl+C khi đang download -> giữ 21 MB trong .part; chạy lại "get" -> tải tiếp, file cuối giống hệt bản gốc (so sánh từng byte)

### 16. Thao tác với file (sửa tên, xóa, copy, di chuyển) - 2.00/2 điểm (8/8 kiểm thử)

- ✅ Trưởng nhóm đổi tên file
- ✅ Đổi tên trùng file đã có -> 409; tên mới chứa "/" -> 400
- ✅ Thành viên sao chép file sang đường dẫn mới, nội dung giống hệt
- ✅ Sao chép vào một thư mục giữ nguyên tên file (giống lệnh cp)
- ✅ Trưởng nhóm di chuyển file sang thư mục khác
- ✅ Trưởng nhóm xóa file
- ✅ Thành viên thường không được đổi tên / xóa / di chuyển file (403)
- ✅ Đích đã tồn tại -> 409; nguồn không tồn tại -> 404

### 17. Thao tác với thư mục (tạo, sửa tên, xóa, copy, di chuyển) - 3.00/3 điểm (10/10 kiểm thử)

- ✅ Thành viên tạo thư mục
- ✅ Tạo thư mục lồng nhau nhiều cấp
- ✅ Thư mục đã tồn tại -> 409; thư mục cha không tồn tại -> 404
- ✅ Trưởng nhóm đổi tên thư mục (giữ nguyên nội dung bên trong)
- ✅ Thành viên sao chép thư mục ĐỆ QUY: toàn bộ cây thư mục và nội dung file giống hệt
- ✅ Trưởng nhóm di chuyển thư mục vào thư mục khác
- ✅ Không thể di chuyển / sao chép thư mục vào chính nó (400)
- ✅ Trưởng nhóm xóa thư mục không rỗng (xóa đệ quy)
- ✅ Thành viên thường không được đổi tên / xóa / di chuyển thư mục (403)
- ✅ Không thể xóa / đổi tên thư mục gốc của nhóm (400)

### 18. Ghi log hoạt động - 1.00/1 điểm (7/7 kiểm thử)

- ✅ Có file nhật ký server_data/server.log (2597 dòng)
- ✅ Mỗi dòng bắt đầu bằng dấu thời gian YYYY-MM-DD HH:MM:SS
- ✅ Ghi kết nối / ngắt kết nối kèm địa chỉ IP:port và lý do
- ✅ Ghi từng thao tác: tài khoản, lệnh, tham số, mã kết quả (đăng nhập, upload, download, xóa, nhóm...)
- ✅ Ghi cả các thao tác bị từ chối (401, 403, 409...)
- ✅ Ghi dung lượng, thời gian và tốc độ truyền file
- ✅ Không ghi mật khẩu vào log

## Giới hạn của việc chấm tự động

- Bộ chấm kiểm tra hành vi quan sát được qua giao thức và dữ liệu trên đĩa của server; nó không đánh giá chất lượng trình bày, báo cáo hay phần vấn đáp. Giáo viên có thể chấm khác.
- Các phép đo tốc độ chạy trên loopback (cùng máy), không phản ánh băng thông mạng LAN/Internet thực tế.
- Những điểm đề bài không nói rõ (ai được copy/di chuyển, trưởng nhóm rời nhóm...) được chấm theo quy ước thiết kế ghi trong docs/1-tong-quan-va-yeu-cau.md.
