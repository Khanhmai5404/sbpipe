# Danh sách ca kiểm thử sbpipe

| Mã | Nội dung | Kết quả mong đợi |
|---|---|---|
| TC01 | Ghi rồi đọc | Đọc đúng dữ liệu |
| TC02 | Đóng writer khi còn dữ liệu | Đọc hết dữ liệu rồi trả 0 (EOF) |
| TC03 | O_NONBLOCK khi rỗng và khi đầy | -EAGAIN |
| TC04 | Đọc khi rỗng, ghi khi đầy (blocking) | Ngủ, được đánh thức khi có dữ liệu hoặc chỗ trống |
| TC05 | Signal khi đang chờ đọc và chờ ghi | EINTR |
| TC06 | lseek | ESPIPE |
| TC07 | poll | POLLIN, POLLOUT, POLLHUP đúng trạng thái |
| TC08 | sbpipe0 và sbpipe1 | Buffer độc lập |
| TC09 | Con trỏ user không hợp lệ | EFAULT, buffer không đổi |
| TC10 | Truyền 1 MiB | Đúng thứ tự, đủ byte |
| TC11 | 4 writer + 4 reader chạy 65 giây, bản ghi 64 byte có id và số thứ tự | Không hỏng, không mất, không trùng |
| TC12 | rmmod khi file đang mở | Bị từ chối |
| TC13 | rmmod sau khi đóng | Thành công |
| TC14 | insmod capacity=32 | Bị từ chối |
| TC15 | Nạp và gỡ 50 lần | Không lỗi |
| TC16 | Kiểm tra dmesg | Không có BUG, Oops, WARNING |
| TC17 | Đọc ít hơn lượng đang có; ghi 256 byte khi chỉ còn 100 byte trống | Trả về đúng 100 |

Bản bỏ lock (`make bug`) được kiểm bằng TC11 và mong đợi FAIL.
