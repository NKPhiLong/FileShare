# 4. Kiến thức lập trình mạng trong dự án

Tài liệu này đi qua từng điểm kiến thức lập trình mạng được áp dụng. Mỗi điểm gồm:

- **vấn đề** cần giải quyết;
- **cách dự án làm**;
- **vị trí trong mã nguồn**;
- **cách kiểm chứng** (tên kiểm thử trong `tests/grader.py`).

Cuối tài liệu là bộ câu hỏi vấn đáp thường gặp.

---

## 4.1. TCP là dòng byte, không có ranh giới thông điệp

**Vấn đề.** `send(fd, buf, 100)` ở bên gửi **không** đảm bảo bên nhận sẽ `recv()` được đúng 100 byte trong một lần. Có hai hiện tượng:

- **Tách (fragmentation):** 100 byte đến thành nhiều lần `recv()` (ví dụ 37 + 63).
- **Dính (coalescing):** nhiều lần `send()` nhỏ bị gộp vào một lần `recv()`.

Ngoài ra, `send()` cũng có thể chỉ gửi **một phần** dữ liệu khi bộ đệm gửi của kernel đầy.

**Cách làm.**

- `send_all()` và `recv_all()` lặp cho tới khi xử lý **đủ** số byte, đồng thời thử lại khi gặp `EINTR`.
- Đóng gói thông điệp bằng **frame TLV** có tiền tố độ dài. Bên nhận đọc đủ 5 byte header, biết `Length`, rồi đọc đủ `Length` byte payload.

**Mã nguồn.** [common/net.c:32](../common/net.c#L32) `send_all`, [common/net.c:49](../common/net.c#L49) `recv_all`, [common/net.c:113](../common/net.c#L113) `recv_frame`.

**Kiểm chứng.** Hạng mục 1 trong bộ chấm:

- gửi một frame thành 9 lần `send` 1 byte;
- gửi 3 frame trong một lần `send`;
- nhận phản hồi 106 KiB (> 64 KiB) phải ghép từ nhiều lần `recv`.

**So sánh các cách đóng gói.**

| Cách | Ưu | Nhược |
|---|---|---|
| Ký tự kết thúc (`\r\n` như HTTP/FTP/SMTP) | Dễ đọc | Không truyền được dữ liệu nhị phân chứa ký tự đó; phải quét từng byte |
| Độ dài cố định | Đơn giản | Lãng phí, thiếu linh hoạt |
| **Tiền tố độ dài (TLV)** | Truyền được nhị phân, biết trước kích thước để cấp phát/kiểm tra | Phải kiểm tra `Length` không đáng tin |

## 4.2. Thứ tự byte mạng (endianness)

**Vấn đề.** Số nguyên 4 byte `0x00000014` nằm trong bộ nhớ là `14 00 00 00` trên máy little-endian (x86, ARM), nhưng là `00 00 00 14` trên máy big-endian. Hai máy khác kiến trúc sẽ hiểu sai `Length` của nhau.

**Cách làm.** Bên gửi đổi sang thứ tự byte mạng (big-endian) bằng `htonl()`; bên nhận đổi lại bằng `ntohl()`. Cổng trong `sockaddr` cũng dùng `ntohs()`.

Kích thước file (64 bit) được truyền dưới dạng **chuỗi số thập phân** trong payload văn bản. Cách này tránh hẳn vấn đề thứ tự byte của số 64 bit (không có `htonll` chuẩn).

**Mã nguồn.** [common/net.c:77](../common/net.c#L77) `htonl`, [common/net.c:128](../common/net.c#L128) `ntohl`.

## 4.3. Gửi gộp (gather write), thuật toán Nagle và `TCP_NODELAY`

**Vấn đề.** Nếu gửi header 5 byte và payload thành hai lần `send()` nhỏ, có thể dính bẫy **write-write-read**:

1. Thuật toán Nagle giữ gói thứ hai lại, chờ ACK của gói thứ nhất.
2. Bên kia dùng delayed ACK, chờ khoảng 40–200 ms mới gửi ACK.
3. Mỗi lệnh vì thế bị trễ hàng chục tới hàng trăm mili giây.

**Cách làm.**

1. `send_frame()` gửi header và payload trong **một** lời gọi `sendmsg()` với 2 `iovec` (scatter/gather I/O). Hàm này cũng tự xử lý trường hợp gửi thiếu bằng cách dịch con trỏ `iovec`.
2. Bật `TCP_NODELAY` cho các kết nối tương tác.

**Mã nguồn.** [common/net.c:74](../common/net.c#L74) `send_frame`, [common/net.c:289](../common/net.c#L289) `TCP_NODELAY`.

**Kiểm chứng.** Độ trễ khứ hồi PING trung bình trên loopback ≈ **0,1 ms** (300 lần đo).

## 4.4. Vòng đời socket phía server

```
socket() -> setsockopt(SO_REUSEADDR) -> bind() -> listen(backlog=64) -> [poll() -> accept()]*
```

- **`SO_REUSEADDR`:** khi server tắt, các kết nối cũ có thể nằm ở trạng thái `TIME_WAIT` khoảng 1–4 phút. Thiếu tùy chọn này, `bind()` lại cùng cổng sẽ báo `EADDRINUSE`. Bộ chấm khởi động lại server ngay trên cùng cổng để kiểm tra điều này.
- **`backlog`:** độ dài hàng đợi các kết nối đã bắt tay xong nhưng chưa được `accept()`.
- **`accept()`** trả về một **socket mới** cho mỗi client, kèm địa chỉ của client (`inet_ntop` để in IP, `ntohs` để in cổng). Socket lắng nghe vẫn tiếp tục nhận kết nối khác.

**Mã nguồn.** [common/net.c:181](../common/net.c#L181) `tcp_listen`, [server/main.c:98](../server/main.c#L98) `poll`, [server/main.c:103](../server/main.c#L103) `accept`.

## 4.5. `getaddrinfo`, IPv4/IPv6 và socket dual-stack

**Cách làm.**

- Cả server và client dùng `getaddrinfo()` thay cho `gethostbyname`/`inet_addr`. Code vì thế độc lập với họ địa chỉ và phân giải được tên miền.
- Client thử **lần lượt** từng địa chỉ mà DNS trả về.
- Server ưu tiên mở socket **IPv6 với `IPV6_V6ONLY = 0`** (dual-stack). Client IPv4 kết nối vào socket này xuất hiện dưới dạng địa chỉ ánh xạ `::ffff:127.0.0.1`. Server nhận ra địa chỉ ánh xạ bằng `IN6_IS_ADDR_V4MAPPED` và in lại thành `127.0.0.1` cho dễ đọc.

**Mã nguồn.** [common/net.c:190](../common/net.c#L190), [common/net.c:206](../common/net.c#L206), [common/net.c:163](../common/net.c#L163).

**Kiểm chứng.** Bộ chấm kết nối được qua cả `127.0.0.1` và `::1`.

## 4.6. `connect()` có timeout (non-blocking connect)

**Vấn đề.** `connect()` ở chế độ blocking có thể treo hàng chục giây khi máy đích không trả lời, vì SYN bị thả và hệ điều hành gửi lại nhiều lần.

**Cách làm.**

1. Đặt socket ở chế độ `O_NONBLOCK`; `connect()` trả `EINPROGRESS`.
2. Dùng `poll(POLLOUT, timeout)` để chờ socket "ghi được".
3. Đọc `getsockopt(SO_ERROR)` để biết bắt tay 3 bước thành công hay lỗi (ví dụ `ECONNREFUSED`).
4. Trả socket về chế độ blocking.

**Mã nguồn.** [common/net.c:225](../common/net.c#L225) `tcp_connect`.

## 4.7. Mô hình vào/ra trên server: thread-per-connection

**Cách làm.**

- Luồng chính chạy `poll()` + `accept()`, rồi giao mỗi kết nối cho một luồng (`pthread_create`, detached, stack 1 MiB).
- Mỗi luồng dùng socket blocking, nên code xử lý truyền file nhiều GB là code tuần tự, dễ đọc.
- Kết nối vượt giới hạn (`-m`) nhận phản hồi **503** rồi bị đóng (bảo vệ quá tải).
- Bộ đếm kết nối dùng `atomic_int`.

Phần so sánh với `fork`, `select`/`poll`/`epoll` nằm ở [2-kien-truc.md](2-kien-truc.md#23-mô-hình-vàora-và-đồng-thời).

**Mã nguồn.** [server/main.c:96-130](../server/main.c#L96), [server/handlers.c:1173](../server/handlers.c#L1173) `client_thread`.

**Kiểm chứng.**

- **50 client đồng thời** cùng đăng ký, tạo nhóm, upload và download: hoàn tất trong khoảng 0,25 giây.
- Client "treo" giữa một frame không làm chậm client khác.
- `-m 3` thì kết nối thứ 4 nhận 503.
- 200 lần kết nối/ngắt liên tiếp không rò rỉ file descriptor (11 → 11).

## 4.8. Timeout và phát hiện kết nối "chết"

| Cơ chế | Tác dụng | Vị trí |
|---|---|---|
| `SO_RCVTIMEO` / `SO_SNDTIMEO` | `recv`/`send` trả `EAGAIN` nếu quá N giây; server đóng kết nối không hoạt động (idle timeout, mặc định 600 s, chỉnh bằng `-t`) | [common/net.c:276](../common/net.c#L276), [server/handlers.c:1188](../server/handlers.c#L1188) |
| `SO_KEEPALIVE` | Hệ điều hành định kỳ gửi gói thăm dò trên kết nối im lặng, phát hiện máy bên kia mất điện / rút cáp (kết nối nửa mở) | [common/net.c:291](../common/net.c#L291) |
| `recv()` trả 0 | Bên kia đóng bình thường (gửi FIN) | [common/net.c:55](../common/net.c#L55) |
| `ECONNRESET` | Bên kia gửi RST (đóng đột ngột, tiến trình bị giết) | `recv_frame` trả `FR_ERR` |

**Kiểm chứng.**

- Với `-t 2`, kết nối im lặng bị đóng sau đúng ≈ 2,0 s.
- Client đóng bằng RST (`SO_LINGER = 0`) giữa lúc upload: server không sập, phiên được dọn, đăng nhập lại được.

## 4.9. SIGPIPE và các tín hiệu

**Vấn đề.** Ghi vào socket mà bên kia đã đóng sẽ sinh tín hiệu **SIGPIPE**. Hành vi mặc định của SIGPIPE là **giết tiến trình**: một client tắt ngang có thể làm sập cả server.

**Cách làm.**

- Server và client đều đặt `signal(SIGPIPE, SIG_IGN)`.
- Server gửi kèm cờ `MSG_NOSIGNAL` (Linux) và đặt tùy chọn `SO_NOSIGPIPE` (macOS).
- Khi đó `send()` trả lỗi `EPIPE`, server xử lý như mất kết nối.
- SIGINT/SIGTERM được đăng ký bằng `sigaction` (không đặt `SA_RESTART`). Handler chỉ đặt một cờ kiểu `sig_atomic_t`; vòng lặp chính tự kiểm tra cờ và tắt êm: đóng socket lắng nghe, lưu dữ liệu, thoát với mã 0.
- Client dùng cùng cơ chế: Ctrl+C trong lúc truyền chỉ đặt cờ, vòng lặp truyền thấy cờ thì gửi `ABORT`.

**Mã nguồn.** [server/main.c:65](../server/main.c#L65), [common/net.c:22](../common/net.c#L22), [client/main.c:922](../client/main.c#L922).

## 4.10. TCP là song công: hủy download khi đang nhận

**Vấn đề.** Trong lúc server đang đẩy dữ liệu file, làm sao client yêu cầu dừng mà **không phải đóng kết nối**?

**Cách làm.**

- Kết nối TCP có hai chiều độc lập. Client gửi frame `ABORT` ngược chiều ngay khi đang nhận `DATA`.
- Trước mỗi khối, server gọi `poll(fd, POLLIN, 0)` (timeout 0, không chặn) để xem có dữ liệu đến hay không. Nếu có `ABORT`, server dừng và gửi lại `ABORT`.
- Client tiếp tục đọc và ghi nốt các `DATA` còn trên đường, cho tới khi gặp `ABORT`/`END`. Nhờ vậy hai bên vẫn **đồng bộ frame** và kết nối dùng tiếp được.

**Mã nguồn.** [server/handlers.c:1035-1056](../server/handlers.c#L1035), [client/main.c:791](../client/main.c#L791).

**Kiểm chứng.**

- Bộ chấm: dừng download ở 5 MB, rồi `PING` trên cùng kết nối vẫn trả 200.
- Client C: nhấn Ctrl+C khi đang `get`, chạy lại `get` thì tải tiếp.

## 4.11. Truyền file kích thước lớn bất kỳ

| Kỹ thuật | Giải thích | Vị trí |
|---|---|---|
| Truyền theo khối 64 KiB | Bộ nhớ server **không phụ thuộc** kích thước file. Đo được: RSS ≈ 2,9 MB khi upload file 1 GiB. | `h_upload`, `h_download` |
| Số nguyên 64 bit | Kích thước và offset dùng `uint64_t`, `off_t`, `strtoull`, nên file > 4 GiB được xử lý đúng. Đã kiểm thử với khai báo 5 GiB. | `parse_u64` ([common/util.c:155](../common/util.c#L155)) |
| Kiểm tra dung lượng đĩa trước | `fstatvfs()`; không đủ chỗ thì trả 507 ngay, không nhận dữ liệu vô ích | [server/handlers.c:881](../server/handlers.c#L881) |
| File tạm `.part` + `rename()` nguyên tử | Người khác không thấy file dở dang; file chỉ "xuất hiện" khi đã kiểm tra xong | [server/handlers.c:964](../server/handlers.c#L964) |
| Tiếp tục khi bị ngắt (resume) | Upload: server trả `offset` = kích thước `.part`. Download: client gửi `offset` = kích thước `.part` cục bộ. | [server/handlers.c:850](../server/handlers.c#L850), [server/handlers.c:994](../server/handlers.c#L994) |
| `flock()` | Hai kết nối không cùng ghi một `.part` (ví dụ phiên cũ chưa được dọn xong) | [server/handlers.c:869](../server/handlers.c#L869) |
| Từ chối dữ liệu thừa | Gửi quá kích thước khai báo thì trả 400 và đóng kết nối | [server/handlers.c:918](../server/handlers.c#L918) |

**Bài học thực tế.** Lỗi đầu tiên bộ kiểm thử tìm ra nằm đúng ở phần resume download. Hàm băm phần đầu file dùng `pread()`, mà `pread()` **không** dịch con trỏ file. Vì thiếu `lseek(fd, offset)`, server gửi lại dữ liệu từ đầu file. Bộ chấm ban đầu không phát hiện được, vì dữ liệu thử lặp với chu kỳ 1 MiB, trùng với offset 10 MiB.

Lỗi được phát hiện khi chạy client C thật với file ngẫu nhiên 900 MB: so sánh `cmp` lệch đúng tại byte `offset + 1`. Sau khi sửa, bộ chấm được đổi sang dữ liệu có chu kỳ MiB + 4099 byte. Mình đã xác nhận bộ chấm mới **báo lỗi trên bản cũ** và **đạt trên bản đã sửa**.

## 4.12. Toàn vẹn dữ liệu đầu-cuối (SHA-256)

**Vì sao cần, khi TCP đã có checksum?**

- Checksum của TCP chỉ có 16 bit và yếu: một số kiểu lỗi kép không phát hiện được.
- Checksum TCP chỉ bảo vệ **trên đường truyền**, không bảo vệ lỗi phát sinh trong bộ nhớ, trên đĩa hay do bug ứng dụng (như lỗi resume ở mục 4.11).

**Cách làm.** Cả hai đầu băm SHA-256 **toàn bộ** file trong lúc truyền, kể cả phần đã có trước khi resume. Frame `END` mang giá trị băm của bên gửi.

- Upload sai hash thì nhận 422 và file bị hủy.
- Download sai hash thì client xóa `.part` và báo lỗi.

**Chi phí.** SHA-256 viết bằng C thuần đạt khoảng **124 MB/s** trên máy thử. Đây chính là trần tốc độ truyền đo được (~120 MB/s trên loopback), tức là tốc độ bị giới hạn bởi CPU tính hash chứ không phải bởi mạng. Hướng tối ưu: dùng lệnh phần cứng SHA (ARMv8, Intel SHA-NI) qua OpenSSL, hoặc đổi sang hàm băm nhanh hơn như BLAKE3/xxHash cho mục đích phát hiện lỗi.

## 4.13. Không tin dữ liệu đến từ mạng

| Kiểm tra | Nếu không làm | Vị trí |
|---|---|---|
| `Length ≤ 1 MiB` trước khi `malloc` | Kẻ tấn công gửi `Length = 2 GiB` làm cạn bộ nhớ server | [common/net.c:131](../common/net.c#L131) |
| `Type` hợp lệ | Hiểu sai luồng dữ liệu | `recv_frame` |
| Đúng số tham số mỗi lệnh | Truy cập ngoài mảng | `dispatch` |
| Chuẩn hóa đường dẫn | `../../users.db` đọc được file hệ thống | [common/util.c:52](../common/util.c#L52) |
| `lstat` thay cho `stat` | Symlink dẫn ra ngoài thư mục nhóm | `server/fsops.c` |
| Quyền kiểm tra ở server | Client sửa đổi bỏ qua kiểm tra phía giao diện | [server/handlers.c:109](../server/handlers.c#L109) |
| Đếm byte upload | Ghi tràn quá kích thước khai báo | [server/handlers.c:918](../server/handlers.c#L918) |

**Kiểm chứng.** Hạng mục 1 (frame 2 GiB, Type sai, frame DATA ngoài phiên) và hạng mục 5 (7 dạng path traversal).

## 4.14. Đồng bộ đa luồng

- Một mutex `g_db` bảo vệ toàn bộ dữ liệu dùng chung. Có hai quy tắc:
  1. **Không làm I/O mạng khi đang giữ khóa.** Một client chậm không thể "khóa" cả server.
  2. **Tính toán nặng ngoài khóa.** Ví dụ băm mật khẩu 5000 vòng.
- Sau khi nhả rồi lấy lại khóa, con trỏ vào mảng phải **tìm lại**, vì mảng có thể đã được `realloc` bởi luồng khác ([server/handlers.c:273](../server/handlers.c#L273)).
- Mutex `g_fs` gói thao tác "kiểm tra tồn tại + rename". Thiếu nó sẽ có race kiểu TOCTOU: hai người cùng tạo một tên.
- `O_EXCL` khi copy file và `mkdir` vốn đã là thao tác "tạo nếu chưa có" nguyên tử của hệ điều hành.

## 4.15. Ghi file dữ liệu an toàn

Mỗi lần thay đổi, server ghi ra `*.tmp` rồi `rename()` đè lên file cũ ([server/db.c:156](../server/db.c#L156)). Trên POSIX, `rename` trong cùng hệ thống file là nguyên tử: người đọc chỉ thấy bản cũ hoặc bản mới, không bao giờ thấy bản ghi dở, kể cả khi server sập giữa chừng.

## 4.16. Bảo mật đường truyền: giới hạn và hướng phát triển

- **Hiện tại:** mật khẩu và dữ liệu đi qua mạng dạng **rõ** (plaintext). Ai bắt gói (Wireshark, `tcpdump -i lo0 port 9000 -X`) cũng đọc được.
- **Hướng phát triển:**
  - Bọc socket bằng **TLS** (OpenSSL: `SSL_new`, `SSL_set_fd`, `SSL_accept`/`SSL_connect`, `SSL_read`/`SSL_write`) và giữ nguyên tầng frame.
  - Hoặc trao đổi khóa Diffie-Hellman rồi mã hóa đối xứng.
- Phía lưu trữ đã có: băm mật khẩu có salt và lặp, so sánh thời gian hằng, khóa tạm khi đăng nhập sai nhiều lần.

---

## 4.17. Câu hỏi vấn đáp thường gặp

**1. Vì sao không dùng UDP?**
Truyền file cần tin cậy, đúng thứ tự, không trùng lặp. Nếu dùng UDP thì phải tự làm đánh số, ACK, gửi lại, kiểm soát luồng và tắc nghẽn, tức là làm lại TCP. TCP cung cấp sẵn những thứ đó và có cơ chế kiểm soát tắc nghẽn công bằng với các luồng khác trên mạng.

**2. Nếu `recv()` trả về ít byte hơn yêu cầu thì sao?**
Đó là hành vi bình thường của TCP. `recv_all()` lặp tới khi đủ. Hàm chỉ coi là lỗi khi `recv` trả 0 (bên kia đóng) hoặc −1 mà không phải `EINTR`.

**3. Làm sao server biết client đã ngắt kết nối?**

- `recv()` trả 0: bên kia gửi FIN.
- `recv`/`send` lỗi `ECONNRESET`/`EPIPE`: bên kia gửi RST.
- Kết nối im lặng quá `SO_RCVTIMEO`: server chủ động đóng.
- `SO_KEEPALIVE`: phát hiện kết nối nửa mở.

Khi đó server hủy phiên, giữ `.part` và ghi log `DISCONNECT` kèm lý do.

**4. Thread-per-connection có nhược điểm gì? Khi nào nên dùng `epoll`?**
Mỗi luồng tốn stack (ở đây 1 MiB bộ nhớ ảo) và chi phí chuyển ngữ cảnh. Vài nghìn kết nối là giới hạn hợp lý. Hệ thống cần chục nghìn kết nối đồng thời (C10K) nên dùng `epoll`/`kqueue` + socket non-blocking + máy trạng thái cho từng kết nối, hoặc thread pool kết hợp event loop.

**5. Tại sao cần `SO_REUSEADDR`?**
Sau khi đóng, bên chủ động đóng giữ kết nối ở trạng thái `TIME_WAIT` (2×MSL) để gói trễ không lẫn vào kết nối mới. Thiếu `SO_REUSEADDR`, server khởi động lại ngay sẽ bị `bind: Address already in use`.

**6. Nagle là gì, vì sao tắt?**
Nagle gộp các gói nhỏ lại khi còn dữ liệu chưa được ACK, để giảm số gói tin. Với giao thức hỏi–đáp nhỏ, Nagle kết hợp delayed ACK có thể gây trễ 40–200 ms mỗi lệnh. Dự án vừa gửi mỗi frame bằng **một** `sendmsg`, vừa bật `TCP_NODELAY`.

**7. Tại sao truyền kích thước file dạng chuỗi mà `Length` lại dạng nhị phân?**
`Length` cần cố định 4 byte để đọc header trước khi biết gì khác. Kích thước file nằm trong payload văn bản cùng các tham số khác. Dạng chuỗi tránh được vấn đề thứ tự byte của số 64 bit và dễ đọc trong log.

**8. Upload bị đứt ở 70% thì sao?**
Phần đã nhận nằm trong `parts/<hash>.part`. Lần `UPLOAD` sau với cùng nhóm, đường dẫn và tài khoản, server trả `150 READY <offset>`. Client băm `[0, offset)` của file cục bộ rồi gửi tiếp từ `offset`. SHA-256 cuối cùng kiểm tra toàn bộ file, kể cả phần cũ.

**9. Hai người cùng upload một tên file thì sao?**
Mỗi người có `.part` riêng (khóa gồm cả tên tài khoản). Ai xong trước sẽ `rename` thành công, việc này thực hiện dưới mutex `g_fs`. Người sau nhận 409, vì upload không được ghi đè file đã có.

**10. Thành viên đang đăng nhập bị trưởng nhóm xóa thì còn truy cập được không?**
Không. Quyền được kiểm tra lại từ dữ liệu dùng chung ở **mỗi** yêu cầu, không lưu trong phiên. Kiểm thử "Thành viên bị xóa mất quyền truy cập NGAY LẬP TỨC" xác nhận điều này.

**11. Chống path traversal như thế nào?**
`normalize_path` tách đường dẫn theo `/` và từ chối mọi thành phần:

- là `.` hoặc `..`;
- bắt đầu bằng `.`;
- chứa `\` hoặc ký tự điều khiển.

Kết quả luôn được nối dưới `server_data/groups/<id>/`. Server dùng `lstat` nên không đi theo symlink.

**12. Mật khẩu lưu thế nào?**
Mỗi tài khoản có salt ngẫu nhiên 16 byte, giá trị lưu là SHA-256 lặp 5000 vòng của (salt, mật khẩu). Salt chống bảng tra sẵn (rainbow table); lặp nhiều vòng làm chậm dò mật khẩu. So sánh hash dùng thời gian hằng. Sai 5 lần liên tiếp thì tài khoản bị khóa 30 giây.

**13. Vì sao mỗi tài khoản chỉ một phiên?**
Đây là quy ước đơn giản cho quản lý phiên: trạng thái online rõ ràng, tránh hai nơi cùng upload một `.part`. Khi kết nối cũ mất, phiên được hủy ngay, nên người dùng đăng nhập lại được.

**14. Làm sao chứng minh server không đọc cả file vào RAM?**
Bộ chấm đo RSS của tiến trình server trong lúc upload file 1 GiB: khoảng 2,9 MB trước và trong khi upload. Mỗi luồng chỉ cấp phát một khối 64 KiB.

**15. Bắt gói bằng Wireshark thấy gì?**
Lọc `tcp.port == 9000` trên giao diện loopback. Sẽ thấy:

- bắt tay 3 bước;
- frame `REQ` dạng `01 00 00 00 xx` rồi tới chữ `LOGIN\n…` (mật khẩu ở dạng rõ, xem mục 4.16);
- các segment `DATA` 64 KiB khi truyền file;
- FIN/RST khi đóng.
