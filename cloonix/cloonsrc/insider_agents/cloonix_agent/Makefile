OBJ_DIR=./obj/
STRIP ?= strip
WARNINGS=-Wall 
EXE = cloonix-agent

# SIDE: main_kvm.c wifi.c hwsim_nl.c radio_wifi.c bt.c (kvm), main_cnt.c wifi_none.c
# bt_none.c small_ip.c (cnt).
SIDE ?= main_kvm.c wifi.c hwsim_nl.c radio_wifi.c bt.c
SRC = action.c  \
      $(SIDE) \
      cloonix_agent.c \
      sock.c \
      nonblock.c \
      sock_header.c \
      rx_pktbuf.c \
      cloonix_cxp_serv.c \
      cxp_wire.c \
      dhcp.c \
      net_bytes.c

VPATH=src:../../glob_include
INCLUDES= -I./src -I../../glob_include
CFLAGS+= -O2 -fno-strict-aliasing -g -DGUEST_AGENT $(WARNINGS) $(INCLUDES)
all: $(shell mkdir -p ./obj) $(EXE)
OBJ = $(SRC:.c=.o)
OBJS = $(addprefix $(OBJ_DIR), $(OBJ))

$(OBJ_DIR)%.o: %.c
	$(CC) $(CFLAGS) -c $^ -o $@

$(EXE): $(OBJS)
	$(CC) $(LDFLAGS) $^ -lutil -o $(EXE)
	$(STRIP) $(EXE)

clean:
	@-rm -vrf $(OBJ_DIR) $(EXE)

