# The daemons of a net: the Makefile of each gives EXE, SRC and LIBS.
CC = gcc
IO = ../lib_io_clownix
CFLAGS += -O2 -g -Wall -fno-strict-aliasing \
          -Wno-format-overflow -Wno-format-truncation \
          -I$(IO)/include -I../lib_rpc_clownix/include -I../glob_include
OBJ = $(SRC:%.c=obj/%.o)
VPATH = src:../glob_include

$(EXE): $(OBJ) $(IO)/libio_clownix.a
	$(CC) $(CFLAGS) $(LDFLAGS) $(OBJ) -o $@ -L$(IO) -lio_clownix $(LIBS)

$(IO)/libio_clownix.a:
	$(MAKE) -C $(IO)

obj/%.o: %.c
	@mkdir -p obj
	$(CC) $(CFLAGS) -MMD -c $< -o $@

-include $(wildcard obj/*.d)

sources:
	@echo $(foreach f,$(SRC),$(wildcard src/$(f) ../glob_include/$(f)))

clean:
	@-rm -rf obj $(EXE)
