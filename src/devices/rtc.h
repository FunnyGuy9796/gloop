#ifndef RTC_H
#define RTC_H

struct rtc_time {
    int year, month, day, hour, min, sec;
};

struct rtc_time rtc_now();
int64_t rtc_to_unix(struct rtc_time t);

#endif