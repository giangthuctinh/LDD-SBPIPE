ifneq ($(KERNELRELEASE),)

obj-m := simplebuf.o

else

KDIR ?= /lib/modules/$(shell uname -r)/build
KERNEL_CC ?= x86_64-linux-gnu-gcc

.PHONY: all clean load unload

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) CC=$(KERNEL_CC) modules

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

load: all
	sudo insmod ./simplebuf.ko

unload:
	sudo rmmod simplebuf

endif
