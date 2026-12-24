#include <stdint.h>
#include "rtc.h"
#include "../misc.h"
#include "../multi/spinlock.h"

static spinlock_t lock;

static uint8_t cmos_read(uint8_t reg) {
    outb(0x70, reg);

    return inb(0x71);
}

static void rtc_read_raw(uint8_t r[6]) {
    static const uint8_t regs[6] = {0x00, 0x02, 0x04, 0x07, 0x08, 0x09};

    while (cmos_read(0x0A) & 0x80);

    for (int i = 0; i < 6; i++)
        r[i] = cmos_read(regs[i]);
}

static int bcd(uint8_t v) {
    return (v >> 4) * 10 + (v & 0x0f);
}

struct rtc_time rtc_now() {
    uint8_t a[6], b[6];

    spin_lock(&lock);

    do {
        rtc_read_raw(a);
        rtc_read_raw(b);
    } while (memcmp(a, b, sizeof a));

    uint8_t status_b = cmos_read(0x0B);
    int pm = a[2] & 0x80;
    
    a[2] &= 0x7F;

    int v[6];

    for (int i = 0; i < 6; i++)
        v[i] = (status_b & 0x04) ? a[i] : bcd(a[i]);

    if (!(status_b & 0x02))
        v[2] = v[2] % 12 + (pm ? 12 : 0);
    
    spin_unlock(&lock);

    return (struct rtc_time){
        .sec = v[0], .min = v[1], .hour = v[2],
        .day = v[3], .month = v[4], .year = 2000 + v[5],
    };
}

static int64_t days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    
    int era = y / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

    return (int64_t)era * 146097 + doe - 719468;
}

int64_t rtc_to_unix(struct rtc_time t) {
    return days_from_civil(t.year, t.month, t.day) * 86400 + t.hour * 3600 + t.min * 60 + t.sec;
}