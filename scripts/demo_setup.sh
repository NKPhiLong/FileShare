#!/bin/sh
# Chuẩn bị môi trường demo: biên dịch, xóa dữ liệu cũ, tạo thư mục làm việc
# riêng cho từng người dùng và các file mẫu.
#
#   ./scripts/demo_setup.sh            # file lớn 1500 MB
#   BIG_MB=500 ./scripts/demo_setup.sh # file lớn nhỏ hơn (máy chậm)
set -e
cd "$(dirname "$0")/.."
BIG_MB=${BIG_MB:-1500}

echo "== Biên dịch"
make -s

echo "== Xóa dữ liệu server cũ (server_data) và thư mục demo cũ"
rm -rf server_data demo

echo "== Tạo thư mục làm việc cho alice, bob, carol, dave"
mkdir -p demo/alice demo/bob demo/carol demo/dave

printf 'Biên bản họp nhóm\n- Hoàn thành giao thức FileShare/1.0\n- Demo thứ Sáu\n' > demo/alice/bien_ban_hop.txt
head -c 2500000 /dev/urandom > "demo/bob/Báo cáo cuối kỳ.docx"
head -c 300000 /dev/urandom > demo/bob/so_do_kien_truc.png
printf 'Ghi chú của Carol\n' > demo/carol/ghi_chu.txt

echo "== Tạo file lớn ${BIG_MB} MB cho phần demo tạm dừng / tiếp tục (mất vài giây)"
head -c "$((BIG_MB * 1024 * 1024))" /dev/urandom > demo/bob/video_lon.bin

echo
echo "Xong. Mở 4-5 cửa sổ terminal tại thư mục dự án:"
echo "  T1 (server): ./fs_server -p 9000"
echo "  T2 (alice) : cd demo/alice && ../../fs_client -p 9000"
echo "  T3 (bob)   : cd demo/bob   && ../../fs_client -p 9000"
echo "  T4 (carol) : cd demo/carol && ../../fs_client -p 9000"
echo "  T5 (dave)  : python3 scripts/tan_cong_thu.py   (thử tấn công, mục 3.4 của kịch bản)"
