EXE = cloonix-kvm
CC = gcc
CFLAGS += -O2 -g -Wall -Wextra -Wstrict-prototypes \
          -Wno-format-truncation -pthread -I../glob_include

SRC = src/kvm.c src/cpu.c src/boot.c src/acpi.c src/legacy.c src/pci.c \
      src/virtio.c src/v_blk.c src/v_net.c src/v_ports.c src/image.c \
      src/inflate.c src/ext4.c src/vfat.c src/order.c src/v_screen.c src/v_input.c \
      src/jail.c src/stats.c

$(EXE): $(SRC) src/kvm.h
	$(CC) $(CFLAGS) $(LDFLAGS) $(SRC) -o $(EXE)

clean:
	@-rm -f $(EXE)
