# 3. Đặc tả giao thức FileShare/1.0

Giao thức tầng ứng dụng, chạy trên **TCP**, cổng mặc định **9000**. Giao thức gồm hai tầng:

1. **Tầng khung (framing):** chia dòng byte TCP thành các frame có ranh giới rõ ràng.
2. **Tầng thông điệp:** nội dung của từng loại frame (yêu cầu, phản hồi, dữ liệu file).

## 3.1. Tầng khung: frame TLV

```
 0        1                               5                       5+Length
 +--------+-------------------------------+---------------------------+
 |  Type  |     Length (uint32, big-endian)|   Payload (Length byte)   |
 +--------+-------------------------------+---------------------------+
```

| Trường | Kích thước | Ý nghĩa |
|---|---|---|
| Type | 1 byte | Loại frame (bảng dưới) |
| Length | 4 byte, thứ tự byte mạng (big-endian) | Số byte payload, tối đa **1 MiB** (1 048 576) |
| Payload | Length byte | Nội dung |

| Type | Tên | Chiều | Payload |
|---:|---|---|---|
| 1 | `REQ` | client → server | `LỆNH\nTHAM_SỐ_1\nTHAM_SỐ_2…` (UTF-8) |
| 2 | `RES` | server → client | `MÃ\nTHÔNG_ĐIỆP[\nDÒNG_DỮ_LIỆU…]` (UTF-8, các cột phân cách bằng TAB) |
| 3 | `DATA` | cả hai chiều | Một khối dữ liệu file, nhị phân, ≤ 64 KiB khi gửi |
| 4 | `END` | cả hai chiều | Kết thúc luồng dữ liệu; payload = SHA-256 (64 ký tự hex) của **toàn bộ** file |
| 5 | `ABORT` | cả hai chiều | Hủy truyền giữa chừng; payload = lý do (tùy ý) |

**Quy tắc bên nhận:**

1. Đọc **đủ 5 byte** header. Gọi `recv()` lặp lại, vì một lần `recv()` có thể trả ít hơn.
2. Kiểm tra `Type` hợp lệ và `Length ≤ 1 MiB`. Không thỏa thì trả `400`/`413` rồi đóng kết nối, **không** cấp phát bộ nhớ theo `Length`.
3. Đọc **đủ `Length` byte** payload.
4. Hai frame có thể đến chung một lần `recv()`. Một frame cũng có thể bị chia thành nhiều lần. Bên nhận luôn đọc đúng theo `Length`.

**Ví dụ**: yêu cầu `PING` (hex):

```
01 00 00 00 04 50 49 4E 47
│  └─ Length=4 ┘ └ "PING" ┘
└ Type=REQ
```

Yêu cầu đăng nhập: payload `LOGIN\nalice\nalice456` dài 20 byte, nên header là `01 00 00 00 14`.

## 3.2. Tầng thông điệp

### Yêu cầu (`REQ`)

```
LỆNH \n tham_số_1 \n tham_số_2 ...
```

- Tham số được phép chứa khoảng trắng (ví dụ tên file `Báo cáo cuối kỳ.txt`), nhưng không chứa `\n`.
- Số tham số của từng lệnh là cố định. Sai số lượng thì nhận `400`.
- Đường dẫn trong nhóm dùng `/` làm dấu phân cách. Gốc của nhóm là chuỗi rỗng hoặc `/`. Server chuẩn hóa `"/a//b/"` thành `"a/b"` và từ chối `.`, `..`, tên bắt đầu bằng `.`, `\`, ký tự điều khiển.

### Phản hồi (`RES`)

```
MÃ \n thông_điệp_cho_người_dùng [\n dòng_1 \n dòng_2 ...]
```

| Mã | Ý nghĩa |
|---:|---|
| 150 | READY: sẵn sàng truyền dữ liệu file (UPLOAD/DOWNLOAD) |
| 200 | Thành công |
| 400 | Sai cú pháp, tham số hoặc giao thức; đường dẫn không hợp lệ |
| 401 | Chưa đăng nhập / sai tên đăng nhập hoặc mật khẩu |
| 403 | Không đủ quyền (không phải thành viên / không phải trưởng nhóm) |
| 404 | Không tồn tại (nhóm, người dùng, file, yêu cầu, lời mời…) |
| 409 | Xung đột trạng thái (đã tồn tại, đã đăng nhập, đang chờ duyệt…) |
| 413 | Frame vượt quá 1 MiB |
| 422 | SHA-256 không khớp, file bị hủy |
| 423 | Tài khoản tạm khóa do nhập sai mật khẩu nhiều lần |
| 499 | Truyền file bị tạm dừng / hủy (ABORT) |
| 500 | Lỗi phía server |
| 503 | Server quá tải (vượt số kết nối tối đa) |
| 507 | Không đủ dung lượng đĩa |

### Lời chào

Ngay sau khi chấp nhận kết nối, server gửi `RES 200 "FileShare/1.0 sẵn sàng"`. Nếu server quá tải, nó gửi `RES 503` rồi đóng kết nối. Client phải đọc lời chào trước khi gửi yêu cầu đầu tiên.

## 3.3. Danh sách lệnh

Ký hiệu cột **Quyền**: `–` là không cần đăng nhập; `Đ` là đã đăng nhập; `TV` là thành viên nhóm; `TN` là trưởng nhóm.

### Tài khoản và phiên

| Lệnh | Tham số | Quyền | Phản hồi 200 (dòng dữ liệu) | Lỗi thường gặp |
|---|---|---|---|---|
| `PING` | – | – | `PONG` | – |
| `REGISTER` | user, pass | – | – | 400 tên/mật khẩu sai quy tắc, 409 đã tồn tại |
| `LOGIN` | user, pass | – | mã phiên (16 hex) | 401 sai, 409 đã đăng nhập (kết nối này / nơi khác), 423 bị khóa |
| `LOGOUT` | – | Đ | – | 401 |
| `WHOAMI` | – | Đ | `user\t…`, `session\t…`, `address\t…`, `login_time\t…`, `online_seconds\t…` | 401 |
| `PASSWD` | mật khẩu cũ, mới | Đ | – | 401 sai mật khẩu cũ, 400 mật khẩu mới không hợp lệ |

Quy tắc: tên tài khoản dài 3–32 ký tự `[A-Za-z0-9_]`; mật khẩu dài 4–64 ký tự.

### Nhóm

| Lệnh | Tham số | Quyền | Dòng dữ liệu khi 200 | Lỗi thường gặp |
|---|---|---|---|---|
| `GROUP_CREATE` | nhóm | Đ | – | 400 tên sai, 409 trùng |
| `GROUP_LIST` | – | Đ | `tên \t trưởng_nhóm \t số_TV \t vai_trò_của_tôi \t thời_gian_tạo` | – |
| `MEMBER_LIST` | nhóm | TV | `tài_khoản \t leader/member \t thời_gian_tham_gia \t online(0/1)` | 403, 404 |
| `JOIN_REQUEST` | nhóm | Đ | – | 404, 409 (đã là TV / đã xin / đang được mời) |
| `REQUEST_LIST` | nhóm | TN | `tài_khoản \t thời_gian` | 403 |
| `REQUEST_APPROVE` | nhóm, user | TN | – | 403, 404 không có yêu cầu |
| `REQUEST_REJECT` | nhóm, user | TN | – | 403, 404 |
| `INVITE` | nhóm, user | TN | – | 403, 404 user không tồn tại, 409 (đã là TV / đã mời / đang xin vào) |
| `INVITE_LIST` | – | Đ | `nhóm \t người_mời \t thời_gian` | – |
| `INVITE_ACCEPT` | nhóm | Đ | – | 404 không có lời mời |
| `INVITE_DECLINE` | nhóm | Đ | – | 404 |
| `LEAVE` | nhóm | TV | – | 403, 409 trưởng nhóm là thành viên duy nhất |
| `KICK` | nhóm, user | TN | – | 400 tự xóa mình, 403, 404 không phải TV |

`vai_trò_của_tôi` ∈ `leader`, `member`, `requested` (đã xin vào, chờ duyệt), `invited` (được mời, chờ đồng ý), `none`.

### Thư mục và file

| Lệnh | Tham số | Quyền | Mô tả | Lỗi thường gặp |
|---|---|---|---|---|
| `LIST` | nhóm, đường_dẫn | TV | Mỗi dòng: `D/F \t kích_thước \t mtime(epoch) \t tên`; thư mục trước, sắp theo tên | 400 là file, 404 |
| `MKDIR` | nhóm, đường_dẫn | TV | Tạo một cấp thư mục | 404 thư mục cha không tồn tại, 409 đã có |
| `UPLOAD` | nhóm, đường_dẫn, kích_thước | TV | Xem mục 3.4 | 404, 409 đã có file, 507 |
| `DOWNLOAD` | nhóm, đường_dẫn, offset | TV | Xem mục 3.5 | 400 là thư mục / offset lớn hơn kích thước, 404 |
| `RENAME` | nhóm, đường_dẫn, tên_mới | TN | Đổi tên file **hoặc** thư mục (tên mới chỉ gồm một thành phần) | 400, 404, 409 |
| `DELETE` | nhóm, đường_dẫn | TN | Xóa file hoặc thư mục (đệ quy) | 400 gốc, 404 |
| `COPY` | nhóm, nguồn, đích | TV | Sao chép file / thư mục (đệ quy) | 400 đích nằm trong nguồn, 404, 409 |
| `MOVE` | nhóm, nguồn, đích | TN | Di chuyển file / thư mục | 400, 404, 409 |

`COPY`/`MOVE` hoạt động **giống `cp`/`mv`**: nếu `đích` là thư mục đã có (hoặc gốc), mục được đặt **vào trong** thư mục đó với tên cũ.

## 3.4. Luồng UPLOAD (client → server)

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Server
    C->>S: REQ  UPLOAD \n DoAn \n BaoCao/a.bin \n 1073741824
    Note right of S: kiểm tra quyền, đường dẫn, file chưa tồn tại,<br/>dung lượng đĩa; mở parts/<hash>.part + flock
    S-->>C: RES  150 \n READY \n <offset>
    Note left of C: offset > 0 nghĩa là lần trước dở dang:<br/>client băm [0, offset) rồi gửi tiếp từ offset
    loop từng khối ≤ 64 KiB
        C->>S: DATA <khối>
    end
    C->>S: END <sha256 hex của toàn bộ file>
    Note right of S: kiểm tra tổng byte == kích thước,<br/>SHA-256 khớp -> rename() vào thư mục nhóm
    S-->>C: RES  200 \n Upload thành công \n <kích_thước> \n <sha256>
```

- **Tạm dừng:** client gửi `ABORT` thay vì `DATA`. Server trả `RES 499` kèm số byte đã nhận và **giữ** file `.part`.
- **Mất kết nối giữa chừng:** server cũng giữ `.part`. Lần sau, `UPLOAD` với cùng nhóm, đường dẫn và tài khoản sẽ nhận `150` kèm `offset` bằng số byte đã có.
- **Sai lệch:** tổng byte khác kích thước khai báo thì trả `400`; SHA-256 sai thì trả `422`. Trong cả hai trường hợp, `.part` bị xóa và file không được lưu. Gửi **thừa** byte thì nhận `400` và kết nối bị đóng.

## 3.5. Luồng DOWNLOAD (server → client)

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Server
    C->>S: REQ  DOWNLOAD \n DoAn \n BaoCao/a.bin \n <offset>
    S-->>C: RES  150 \n READY \n <kích_thước> \n <offset>
    loop từ offset tới hết file
        S-->>C: DATA <khối ≤ 64 KiB>
    end
    S-->>C: END <sha256 hex của toàn bộ file>
```

- **Tải tiếp:** client gửi `offset` bằng kích thước file `.part` cục bộ. Server băm phần `[0, offset)`, `lseek` tới `offset` rồi gửi phần còn lại. `END` luôn chứa SHA-256 của **toàn bộ** file, để client kiểm tra cả phần đã có.
- **Tạm dừng:** TCP là **song công** (full-duplex), nên trong lúc server đang gửi, client vẫn có thể gửi `ABORT`. Trước mỗi khối, server gọi `poll(fd, POLLIN, 0)`. Thấy `ABORT` thì server dừng và gửi lại `ABORT`; client bỏ qua các `DATA` còn đang trên đường cho tới khi nhận `ABORT` hoặc `END`. Kết nối vẫn đồng bộ và dùng tiếp được.
- Nếu `ABORT` của client tới sau khi server đã gửi `END`, server âm thầm bỏ qua frame `ABORT` lạc đó.

## 3.6. Phiên làm việc mẫu

```
S→C  RES  200 | FileShare/1.0 sẵn sàng
C→S  REQ  LOGIN | bob | ***
S→C  RES  200 | Đăng nhập thành công | 9f2c41d07a6be813
C→S  REQ  GROUP_LIST
S→C  RES  200 | 2 nhóm | DoAn\talice\t3\tmember\t1765950000 | NhomPhu\talice\t1\tnone\t1765950100
C→S  REQ  LIST | DoAn | BaoCao
S→C  RES  200 | 2 mục | D\t0\t1765950300\tAnh | F\t16\t1765950200\tghi_chu.txt
C→S  REQ  DELETE | DoAn | BaoCao/ghi_chu.txt
S→C  RES  403 | Chỉ trưởng nhóm mới có quyền thực hiện thao tác này
```

(Dấu `|` ở đây đại diện cho ký tự `\n` phân cách các trường.)

## 3.7. Vì sao thiết kế như vậy

| Quyết định | Lý do |
|---|---|
| Frame TLV với tiền tố độ dài | Biết trước kích thước nên đọc đúng ranh giới; truyền được dữ liệu nhị phân bất kỳ (khác cách dùng ký tự kết thúc như `\r\n`) |
| `Length` 4 byte, big-endian | Thứ tự byte mạng chuẩn (`htonl`/`ntohl`), máy little-endian và big-endian hiểu như nhau |
| Payload điều khiển dạng văn bản | Dễ debug, dễ đọc trong log và Wireshark; tên file UTF-8 truyền trực tiếp |
| Kích thước file dạng số thập phân 64 bit trong văn bản | Hỗ trợ file > 4 GiB, không phải xử lý `htonll` |
| Dữ liệu file chia thành nhiều frame `DATA` | Không phải nạp cả file vào RAM; có thể chèn `ABORT`; bên nhận vẫn dùng chung bộ đọc frame |
| `END` mang SHA-256 toàn file | Checksum 16 bit của TCP yếu và không bảo vệ qua đĩa hay tiến trình; cần kiểm tra toàn vẹn ở tầng ứng dụng |
| Mã trạng thái kiểu HTTP/FTP | Quen thuộc, dễ phân loại lỗi (4xx do client, 5xx do server) |
| Lời chào khi kết nối | Client biết server sẵn sàng hay quá tải (503) trước khi gửi lệnh |
