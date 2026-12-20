/* rtc.c
Copyright 2021 Carl John Kugler III

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

   http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.

Modified for Apple1-pico-extbus to use the Pico SDK always-on timer
abstraction (RP2040 RTC or RP2350 Powman) instead of hardware/rtc.h.
*/
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "pico/aon_timer.h"
#include "ff.h"
#include "util.h"  // calculate_checksum
#include "rtc.h"

static time_t epochtime;

/* Preserve the most recent clock value across a software reset when possible. */
typedef struct rtc_save {
    uint32_t signature;
    struct timespec timestamp;
    uint32_t checksum;
} rtc_save_t;

static rtc_save_t rtc_save __attribute__((section(".uninitialized_data")));

static bool read_timestamp(struct timespec *timestamp)
{
    return aon_timer_is_running() && aon_timer_get_time(timestamp);
}

static void update_epochtime(void)
{
    if (!read_timestamp(&rtc_save.timestamp)) return;

    rtc_save.signature = 0xBABEBABE;
    rtc_save.checksum = calculate_checksum((uint32_t *)&rtc_save,
                                           offsetof(rtc_save_t, checksum));
    epochtime = rtc_save.timestamp.tv_sec;
}

time_t time(time_t *pxTime)
{
    update_epochtime();
    if (pxTime) *pxTime = epochtime;
    return epochtime;
}

void time_init(void)
{
    if (aon_timer_is_running()) return;

    uint32_t checksum = calculate_checksum((uint32_t *)&rtc_save,
                                           offsetof(rtc_save_t, checksum));
    if (rtc_save.signature == 0xBABEBABE && rtc_save.checksum == checksum)
        (void)aon_timer_start(&rtc_save.timestamp);
}

/* Called by FatFs when creating or updating directory entries. */
DWORD get_fattime(void)
{
    struct timespec timestamp;
    if (!read_timestamp(&timestamp)) return 0;

    struct tm t;
    if (!localtime_r(&timestamp.tv_sec, &t)) return 0;

    int year = t.tm_year + 1900;
    if (year < 1980 || year > 2107) return 0;

    return ((DWORD)(year - 1980) << 25) |
           ((DWORD)(t.tm_mon + 1) << 21) |
           ((DWORD)t.tm_mday << 16) |
           ((DWORD)t.tm_hour << 11) |
           ((DWORD)t.tm_min << 5) |
           ((DWORD)t.tm_sec / 2);
}
