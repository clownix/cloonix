/* time_util.c
 *
 * Wireshark - Network traffic analyzer
 * By Gerald Combs <gerald@wireshark.org>
 * Copyright 1998 Gerald Combs
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#define WS_LOG_DOMAIN LOG_DOMAIN_WSUTIL
#include "time_util.h"

#include <errno.h>

#include <wsutil/epochs.h>

#include <sys/time.h>
#include <sys/resource.h>

/* Test if the given year is a leap year */
#define isleap(y) (((y) % 4) == 0 && (((y) % 100) != 0 || ((y) % 400) == 0))

/* converts a broken down date representation, relative to UTC,
 * to a timestamp; it uses timegm() if it's available.
 *
 * Returns -1 and sets errno to EINVAL on error; returns the timestamp
 * and sets errno to 0 on success.
 */
time_t
mktime_utc(struct tm *tm)
{
	time_t retval;
#ifndef HAVE_TIMEGM
	/*
	 * We don't have timegm(), so use code copied from Glib source
	 * gtimer.c.
	 */
	static const int days_before[] =
		{
			0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
		};

	int yr;

	if (tm->tm_mon < 0 || tm->tm_mon > 11) {
		errno = EINVAL;
		return (time_t) -1;
	}

	retval = (tm->tm_year - 70) * 365;

	/* count number of leap years */
	yr  = tm->tm_year + 1900;
	if (tm->tm_mon + 1 < 3 && isleap(yr))
		yr--;
	retval += (((yr / 4) - (yr / 100) + (yr / 400)) - 477); /* 477 = ((1970 / 4) - (1970 / 100) + (1970 / 400)) */

	retval += days_before[tm->tm_mon] + tm->tm_mday - 1;

	retval = ((((retval * 24) + tm->tm_hour) * 60) + tm->tm_min) * 60 + tm->tm_sec;

	/*
	 * Just in case somebody asked for 1969-12-31 23:59:59 UTC,
	 * which is one second before the Unix epoch.
	 */
	errno = 0;
	return retval;
#else
	retval = timegm(tm);
	/*
	 * If passed a struct tm for 2013-03-01 00:00:00, both
	 * macOS and FreeBSD timegm() return the epoch time
	 * value for 2013-03-01 00:00:00 UTC, but also set
	 * errno to EOVERFLOW.  This may be true of other
	 * implementations based on the tzcode reference
	 * impelementation of timegm().
	 *
	 * The macOS and FreeBSD documentation for timegm() neither
	 * commit to leaving errno alone nor commit to setting it
	 * to a particular value.
	 *
	 * Force errno to 0, and check for an error and set it to
	 * EINVAL iff we got an error.
	 */
	errno = 0;
	if (retval == (time_t)-1) {
		/*
		 * Did somebody ask for 1969-12-31 23:59:59 UTC,
		 * which is one second before the Unix epoch?
		 *
		 * If so, timegm() happened to return the correct
		 * timestamp (whether because it calculated it or
		 * because it failed in some fashion).
		 *
		 * If not, set errno to EINVAL.
		 */
		if (tm->tm_year != (1969 - 1900) ||
		    tm->tm_mon != (12 - 1) ||
		    tm->tm_mday != 31 ||
		    tm->tm_hour != 23 ||
		    tm->tm_min != 59 ||
		    tm->tm_sec != 59)
			errno = EINVAL;
	}
	return retval;
#endif /* !HAVE_TIMEGM */
}

/* Validate the values in a time_t
 * Currently checks tm_year, tm_mon, tm_mday, tm_hour, tm_min, and tm_sec;
 * disregards tm_wday, tm_yday, and tm_isdst.
 * Use this in situations where you wish to return an error rather than
 * normalizing invalid dates; otherwise you could specify, for example,
 * 2020-10-40 (to quote the macOS and probably *BSD manual
 * page for ctime()/localtime()/mktime()/etc., "October 40
 * is changed into November 9").
 */
bool
tm_is_valid(struct tm *tm)
{
	static const int8_t days_in_month[12] = {
		31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
	};

	if (tm->tm_mon < 0 || tm->tm_mon > 11) {
		return false;
	}
	if (tm->tm_mday < 0 || tm->tm_mday >
			((tm->tm_mon == 1 && isleap(tm->tm_year)) ? 29 : days_in_month[tm->tm_mon])) {
		return false;
	}
	if (tm->tm_hour < 0 || tm->tm_hour > 23) {
		return false;
	}
	/* XXX: ISO 8601 and others allow 24:00:00 for end of day, perhaps that
	 * one case should be allowed?
	 */
	if (tm->tm_min < 0 || tm->tm_min > 59) {
		return false;
	}
	if (tm->tm_sec < 0 || tm->tm_sec > 60) {
		/* 60, not 59, to account for leap seconds */
		return false;
	}
	return true;
}


struct tm *
ws_localtime_r(const time_t *timep, struct tm *result)
{
#if defined(HAVE_LOCALTIME_R)
	return localtime_r(timep, result);
#else
	struct tm *aux = localtime(timep);
	if (aux == NULL)
		return NULL;
	*result = *aux;
	return result;
#endif
}


