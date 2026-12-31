EXE = cloonix-lte
SRC = lte_main.c lte_tab.c lte_sec.c lte_rlc.c lte_pdcp.c lte_mac.c \
      lte_radio.c lte_rrc.c lte_nas.c lte_epc.c lte_ip6.c lte_core.c \
      lte_cnf.c lte_sky.c lte_endc.c nr_tab.c nr_sec.c nr_mac.c \
      nr_rlc.c nr_nas.c nr_core.c radio_item.c item_warn.c
LIBS = -lcrypto
TEST = lte_test.c
include ../daemon.mk
include ../sat/selftest.mk
