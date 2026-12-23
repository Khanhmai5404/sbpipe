# sbpipe

Character device hoạt động như pipe, gồm `/dev/sbpipe0` và `/dev/sbpipe1`. Mỗi thiết bị có ring buffer, mutex và wait queue riêng. Hỗ trợ O_NONBLOCK và poll.

## Yêu cầu
Ubuntu x86-64 và các gói: `build-essential linux-headers-$(uname -r)`.

## Build và nạp
    make
    sudo insmod sbpipe.ko            # tùy chọn: capacity=8192
    sudo rmmod sbpipe

## Kiểm thử
    sudo bash tests/run_tests.sh     # bản đúng
    sudo bash tests/run_tests.sh bug # bản bỏ lock, mong đợi phát hiện lỗi

Danh sách ca kiểm thử: `docs/TESTCASES.md`.

Log các lần chạy: `docs/logs/`.
