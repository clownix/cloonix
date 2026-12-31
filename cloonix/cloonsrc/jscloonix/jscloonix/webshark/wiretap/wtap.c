/* Wiretap Library
 * Copyright (c) 1998 by Gilbert Ramirez <gram@alumni.rice.edu>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <config.h>
#include "wtap.h"

int
wtap_pcap_encap_to_wtap_encap(int encap)
{
	switch (encap) {
	case 1:   return WTAP_ENCAP_ETHERNET;
	case 127: return WTAP_ENCAP_IEEE_802_11_RADIOTAP;
	case 147: return WTAP_ENCAP_USER0;
	case 148: return WTAP_ENCAP_USER1;
	case 149: return WTAP_ENCAP_USER2;
	case 256: return WTAP_ENCAP_BLUETOOTH_LE_LL_WITH_PHDR;
	}
	return WTAP_ENCAP_UNKNOWN;
}
