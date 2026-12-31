OBJ_DIR=obj/
LIB = libio_clownix.a
VPATH = ./src/:../glob_include
WARNINGS=-Wall

GLOB_INCLUDE=../glob_include
INCLUDES= -I./src \
          -I./include \
          -I${GLOB_INCLUDE} 

CFLAGS+=-O2 -fno-strict-aliasing -Wno-stringop-truncation -Wno-format-truncation
CFLAGS+=-fPIC -g $(WARNINGS) $(INCLUDES) -lrt 

AR?=ar
RANLIB?=ranlib
CC=gcc

SRC =  pthexec.c \
       json_min.c \
       rx_pktbuf.c \
       sock_header.c \
       pcap_fan.c \
       map_move.c \
       radio_wifi.c \
       hwsim_nl.c \
       radio_beat.c \
       air_link.c \
       log_tail.c \
       name_sane.c \
       intf_flags.c \
       tap_big.c \
       net_bytes.c \
       nl_ask.c \
       netns_file.c \
       ways.c \
       flow_stat.c \
       points.c \
       small_math.c \
       channel.c \
       rpct.c \
       util_sock.c \
       msg_layer.c \
       clownix_timer.c \
       rx_process.c \
       tx_process.c  \
       hmac_cipher.c \
       cloonix_conf_info.c \
       doorways_sock.c \
       file_read_write.c \
       topo_items.c \
       ctrl_link.c

all: $(shell mkdir -p ./obj) $(LIB)

OBJ = $(SRC:.c=.o)
OBJS = $(addprefix $(OBJ_DIR), $(OBJ))
$(OBJ_DIR)%.o: %.c
	$(CC) $(CFLAGS) -c $^ -o $@
$(LIB): $(OBJS)
	$(AR) rc $(LIB) $(OBJS)
	$(RANLIB) $(LIB)
clean:
	@-rm -vf libio_clownix.a $(OBJ_DIR)*.o $(OBJ_DIR)*.a $(VPATH)*~ *~ ./include/*~
