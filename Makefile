KERNEL := bin/gloop
ISO := gloop.iso

LIMINE_DIR := third_party/limine
LIMINE_CONF := limine.conf
ISO_ROOT := iso_root

OVMF := /usr/share/ovmf/x64/OVMF.4m.fd

QEMU := qemu-system-x86_64
QEMUFLAGS := -M q35 -m 2G -serial stdio

CC := /opt/x86_64-cross/bin/x86_64-elf-gcc
LD := /opt/x86_64-cross/bin/x86_64-elf-ld

OS_CC := /home/christopher/gloop/toolchain/bin/x86_64-gloop-gcc

SRC_DIR   := src
BUILD_DIR := build

CFLAGS := -g -O2 -pipe -Wall -Wextra -std=gnu11 \
	-ffreestanding \
	-fno-stack-protector \
	-fno-stack-check \
	-fno-omit-frame-pointer \
	-fno-lto \
	-fPIE \
	-m64 -march=x86-64 \
	-mno-80387 -mno-mmx -mno-sse -mno-sse2 \
	-mno-red-zone -mgeneral-regs-only

CPPFLAGS := -I$(SRC_DIR) -MMD -MP

ASFLAGS := -g -m64

LDFLAGS := -m elf_x86_64 \
	-nostdlib \
	-static \
	-z max-page-size=0x1000 \
	-pie --no-dynamic-linker \
	-T linker.ld

C_SRCS := $(shell find $(SRC_DIR) -type f -name '*.c')
S_SRCS := $(shell find $(SRC_DIR) -type f -name '*.s')

C_OBJS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.c.o,$(C_SRCS))
S_OBJS := $(patsubst $(SRC_DIR)/%.s,$(BUILD_DIR)/%.s.o,$(S_SRCS))
OBJS := $(C_OBJS) $(S_OBJS)
DEPS := $(C_OBJS:.o=.d)

INITRD_DIR := initrd
INITRD_STAGE := $(BUILD_DIR)/initrd-root
INITRD := $(BUILD_DIR)/initrd.tar
INITRD_DEPS  := $(shell find $(INITRD_DIR))

INIT_SRC := $(INITRD_DIR)/bin/init.c
TEST_SRC := $(INITRD_DIR)/bin/test.c

.PHONY: all clean

all: $(KERNEL)

$(KERNEL): $(OBJS) linker.ld
	@mkdir -p $(dir $@)
	$(LD) $(LDFLAGS) $(OBJS) -o $@

$(BUILD_DIR)/%.c.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD_DIR)/%.s.o: $(SRC_DIR)/%.s
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

$(INITRD_DIR)/bin/init: $(INIT_SRC) $(wildcard $(SYSROOT)/usr/lib/libc.a)
	$(OS_CC) -static $< -o $@

$(INITRD_DIR)/bin/test: $(TEST_SRC) $(wildcard $(SYSROOT)/usr/lib/libc.a)
	$(OS_CC) -static $< -o $@

$(INITRD): $(INITRD_DEPS) $(INITRD_DIR)/bin/init $(INITRD_DIR)/bin/test
	rm -rf $(INITRD_STAGE)
	mkdir -p $(INITRD_STAGE)/bin
	cp -a $(INITRD_DIR)/. $(INITRD_STAGE)/
	cp $(INITRD_DIR)/bin/init $(INITRD_STAGE)/bin/init
	cp $(INITRD_DIR)/bin/test $(INITRD_STAGE)/bin/test
	find $(INITRD_STAGE) -mindepth 1 -maxdepth 1 -printf '%P\0' | \
		tar --format=ustar -cf $@ -C $(INITRD_STAGE) --null -T -

iso: $(ISO)

$(ISO): $(KERNEL) $(INITRD) $(LIMINE_CONF)
	@command -v xorriso >/dev/null || { echo "xorriso not found"; exit 1; }
	@test -f $(LIMINE_DIR)/limine-bios-cd.bin || { echo "Limine binaries not found in $(LIMINE_DIR)/"; exit 1; }
	@test -x $(LIMINE_DIR)/limine || $(MAKE) -C $(LIMINE_DIR)
	rm -rf $(ISO_ROOT)
	mkdir -p $(ISO_ROOT)/boot/limine $(ISO_ROOT)/EFI/BOOT
	cp $(KERNEL) $(ISO_ROOT)/boot/kernel
	cp $(INITRD) $(ISO_ROOT)/boot/initrd.tar
	cp $(LIMINE_CONF) $(ISO_ROOT)/boot/limine/
	cp $(LIMINE_DIR)/limine-bios.sys \
	   $(LIMINE_DIR)/limine-bios-cd.bin \
	   $(LIMINE_DIR)/limine-uefi-cd.bin \
	   $(ISO_ROOT)/boot/limine/
	cp $(LIMINE_DIR)/BOOTX64.EFI $(ISO_ROOT)/EFI/BOOT/
	xorriso -as mkisofs -R -r -J \
	   -b boot/limine/limine-bios-cd.bin \
	   -no-emul-boot -boot-load-size 4 -boot-info-table \
	   -hfsplus -apm-block-size 2048 \
	   --efi-boot boot/limine/limine-uefi-cd.bin \
	   -efi-boot-part --efi-boot-image --protective-msdos-label \
	   $(ISO_ROOT) -o $@
	$(LIMINE_DIR)/limine bios-install $@

run: $(ISO)
	$(QEMU) $(QEMUFLAGS) -cdrom $(ISO) -boot d

run-uefi: $(ISO)
	$(QEMU) $(QEMUFLAGS) -bios $(OVMF) -cdrom $(ISO) -boot d

clean:
	rm -rf $(BUILD_DIR) bin $(ISO_ROOT) $(ISO)

-include $(DEPS)

MLIBC_DIR := third_party/mlibc
MLIBC_BUILD := $(MLIBC_DIR)/build
SYSROOT := $(CURDIR)/sysroot
CROSS_FILE := $(CURDIR)/toolchain-config/gloop.cross

export PATH := $(CURDIR)/toolchain/bin:$(PATH)

.PHONY: mlibc

mlibc: $(MLIBC_BUILD)/build.ninja
	ninja -C $(MLIBC_BUILD)
	DESTDIR=$(SYSROOT) ninja -C $(MLIBC_BUILD) install

$(MLIBC_BUILD)/build.ninja: $(CROSS_FILE)
	rm -rf $(MLIBC_BUILD)
	meson setup --cross-file=$(CROSS_FILE) --prefix=/usr \
	    -Ddefault_library=static $(MLIBC_BUILD) $(MLIBC_DIR)