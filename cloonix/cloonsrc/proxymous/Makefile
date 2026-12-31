IO_CLOWNIX=../lib_io_clownix
RPC_CLOWNIX=../lib_rpc_clownix
GLOB_INCLUDE=../glob_include

OBJ_DIR=obj/
EXE = cloonix-proxymous
WARNINGS = -g -Wall -Wno-format-truncation -Wno-format-overflow
VPATH = src
SRC = c2c_peer.c \
      udp_proxy.c \
      sig_process.c \
      set_config.c \
      relay_peer.c \
      jsweb_relay.c \
      nat_main.c \
      nat_host.c \
      demo_exec.c \
      proxy_tls.c \
      dir_watch.c \
      make_cert.c \
      main.c

INCLUDES = -I./src \
           -I${IO_CLOWNIX}/include \
           -I${RPC_CLOWNIX}/include \
           -I${GLOB_INCLUDE}

# rpc uses io, so rpc comes first for a static link
LIBS = -L${RPC_CLOWNIX} -lrpc_clownix \
       -L${IO_CLOWNIX} -lio_clownix \
       -lssl -lcrypto 

CFLAGS += -O2 -fno-strict-aliasing -Wno-stringop-truncation $(WARNINGS) $(INCLUDES)
LDFLAGS+= -g

CC=gcc 

all: $(shell mkdir -p ./obj) $(EXE)
OBJ = $(SRC:.c=.o)
OBJS = $(addprefix $(OBJ_DIR), $(OBJ))
$(OBJ_DIR)%.o: %.c
	$(CC) $(CFLAGS) -c $^ -o $@
$(EXE): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $(EXE) 
clean:
	@-rm -vf $(OBJ_DIR)*.o $(EXE)
