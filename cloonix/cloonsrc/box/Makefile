EXE = cloonix-box
CC = gcc
CFLAGS += -O2 -g -Wall -Wextra -Wstrict-prototypes \
          -Wno-format-truncation

SRC = src/box.c src/box_calls.c src/box_cgroup.c \
      src/box_exec.c

$(EXE): $(SRC) src/box.h
	$(CC) $(CFLAGS) $(LDFLAGS) $(SRC) -o $(EXE)

clean:
	@-rm -f $(EXE)
