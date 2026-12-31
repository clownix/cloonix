/* fuzz_virtio.c, its rings and its data changed by another cpu of the guest
   while the machine looks at them: a word checked, then read again */
/* build: -Wno-unused-function -ICLOONSRC/kvm/src CLOONSRC/kvm/src/image.c CLOONSRC/kvm/src/inflate.c */
#define OTHER_CPU
#include "fuzz_virtio.c"
