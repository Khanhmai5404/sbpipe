# Bien dich cheo cho QEMU ARM64:
#   make KDIR=/duong/dan/linux ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
# Ban loi (bo lock):  make bug KDIR=... ARCH=arm64 CROSS_COMPILE=...
KDIR ?= /lib/modules/$(shell uname -r)/build
obj-m := sbpipe.o
ccflags-y := -Wall -Werror

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

bug:
	$(MAKE) -C $(KDIR) M=$(PWD) modules ccflags-y="-Wall -Werror -DSBPIPE_BUG_NOLOCK"

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
