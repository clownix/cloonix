/* the same of an nr */
/* build: -ICLOONSRC/lte/src CLOONSRC/lte/src/lte_[!mt]*.c CLOONSRC/lte/src/lte_mac.c CLOONSRC/lte/src/lte_tab.c CLOONSRC/lte/src/nr_*.c CLOONSRC/lte/src/radio_item.c CLOONSRC/glob_include/item_warn.c -Wl,--wrap=item_tx,--wrap=warn_bound */
#define GNB 0
#include "fuzz_lte.c"
