# Makefile to make and run with QEMU. //ember2819

CC      = clang
CPP     = clang++
AS      = nasm
# For MacOS compatability, it must use ld.lld, not just ld.
LD := $(shell command -v x86_64-elf-ld 2>/dev/null || command -v ld.lld 2>/dev/null || command -v ld 2>/dev/null)
OBJCOPY := $(shell command -v llvm-objcopy 2>/dev/null || command -v objcopy 2>/dev/null || command -v x86_64-elf-objcopy 2>/dev/null)
GRUB_MKRESCUE := $(shell command -v x86_64-elf-grub-mkrescue 2>/dev/null || command -v grub-mkrescue 2>/dev/null)

ifeq ($(LD),)
$(error ld.lld not found. Install LLVM/LLD and put ld.lld in PATH.)
endif

ifeq ($(OBJCOPY),)
$(error llvm-objcopy/objcopy not found.)
endif

include_folder = include
CC_FLAGS = -target x86_64-elf -march=x86-64 -m64 -MMD -MP \
           -ffreestanding -nostdlib -fno-builtin -fno-stack-protector \
           -mno-red-zone -mcmodel=kernel \
           -mno-sse -mno-sse2 -mno-avx \
           -g -c $(addprefix -I,$(include_folder)) -DCAUTIOUS -DDEBUG -DSERIAL_ENABLED -Werror
LD_FLAGS = -m elf_x86_64

SOURCES := $(shell find ./kernel -name "*.c" -o -name "*.cpp" -o -name "*.s")
OBJECTS := $(patsubst ./kernel/%.c,./build/%.o,   $(SOURCES))
OBJECTS := $(patsubst ./kernel/%.cpp,./build/%_cpp.o, $(OBJECTS))
OBJECTS := $(patsubst ./kernel/%.s,./build/%_s.o, $(OBJECTS))
DEPS    := $(OBJECTS:.o=.d)

all: grub-iso

build/%.o: kernel/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CC_FLAGS) $< -o $@
build/%_cpp.o: kernel/%.cpp
	@mkdir -p $(dir $@)
	$(CPP) $(CC_FLAGS) $< -o $@
build/%_s.o: kernel/%.s
	@mkdir -p $(dir $@)
	$(AS) -felf64 $< -o $@

kernel.elf: $(OBJECTS)
	$(LD) $(LD_FLAGS) -T linker.ld $^ -o kernel.elf

-include $(DEPS)

ISODIR = isodir

grub-iso: kernel.elf
	@mkdir -p $(ISODIR)/boot/grub
	cp kernel.elf         $(ISODIR)/boot/kernel.elf
	cp boot/grub/grub.cfg $(ISODIR)/boot/grub/grub.cfg
	$(GRUB_MKRESCUE) -o gecko.iso $(ISODIR) --locale-directory=/usr/share/locale
	@echo "gecko.iso built. Boot with:  make run-grub"

run-grub: grub-iso # Advertised by grub-iso and listed in .PHONY, but it didn't exist
	qemu-system-x86_64 -cdrom gecko.iso -boot order=d -serial stdio

run-grub-drive: grub-iso fat32.img
	qemu-system-x86_64 -cdrom gecko.iso -boot order=d \
	  -netdev user,id=net0 \
	  -device e1000,netdev=net0 \
	  -drive file=fat32.img,format=raw,if=ide,index=1

fat32.img:
	dd if=/dev/zero of=fat32.img bs=1M count=32
	mkfs.fat -F 32 -n "GECKOOS" fat32.img
	@echo "fat32.img created."

run-fat32: grub-iso # fat32.img (gecko.iso has no file rule)
	qemu-system-x86_64 \
	  -cdrom gecko.iso \
	  -drive format=raw,file=fat32.img \
	  -boot order=d \
	  -netdev user,id=net0 \
	  -device e1000,netdev=net0 \
	  -monitor stdio

VBOXCreateMachine:
	VBoxManage createvm --name "GECKOOS" --ostype "Other_64" --register
	VBoxManage storagectl "GECKOOS" --name "IDE Controller" --add ide
run-virtualbox: # You have to create the machine first, then you can run geckos in virtualbox
	VBoxManage storageattach "GECKOOS" --storagectl "IDE Controller" --port 0 --device 0 --type dvddrive --medium gecko.iso
	VBoxManage startvm "GECKOOS"

clean:
	rm -f $(OBJECTS) $(DEPS)
	rm -f kernel.elf gecko.iso
	rm -rf $(ISODIR)

.PHONY: all grub-iso run-grub fat32.img run-fat32 clean