#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/fbinfo.h>
#include <string.h>
#include <time.h>

static void put_pixel(void *fb, const struct fb_info *info, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
    if (x >= info->width || y >= info->height)
        return;

    uint32_t *row = (uint32_t *)((uint8_t *)fb + (size_t)y * info->pitch);

    row[x] = ((uint32_t)r << info->red_shift) |
             ((uint32_t)g << info->green_shift) |
             ((uint32_t)b << info->blue_shift);
}

int main(int argc, char **argv, char **envp) {
    struct stat st;

    printf("this is a second userspace process spawned from the first one\n");

    int fb_fd = open("1:/fb0", O_RDWR);

    if (fb_fd < 0) {
        perror("open 1:/fb0");

        return 1;
    }

    if (fstat(fb_fd, &st) != 0) {
        perror("stat 1:/fbo");

        return 1;
    }

    uint32_t *fb = mmap(NULL, st.st_size, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);

    if (fb == MAP_FAILED) {
        perror("mmap");

        return 1;
    }
    
    close(fb_fd);

    for (size_t i = 0; i < st.st_size / 4; i++)
        fb[i] = 0x000000ff;

    struct fb_info info;
    int info_fd = open("1:/fbinfo", O_RDONLY);

    if (info_fd < 0 || read(info_fd, &info, sizeof(info)) != sizeof(info)) {
        perror("fbinfo");

        return 1;
    }

    close(info_fd);

    for (size_t y = 50; y <= 150; y++) {
        for (size_t x = 50; x <= 400; x++)
            put_pixel(fb, &info, x, y, 0xff, 0x00, 0x00);
    }

    munmap(fb, st.st_size);

    struct timespec a, b, ts;

    clock_gettime(CLOCK_MONOTONIC, &a);
    sleep(5);
    clock_gettime(CLOCK_MONOTONIC, &b);
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);

    printf("elapsed: %f s\n", (b.tv_sec - a.tv_sec) + (b.tv_nsec - a.tv_nsec) / 1e9);
    printf("unix time: %lld\n", (long long)time(NULL));
    printf("CPU time: %f\n", ts.tv_sec + ts.tv_nsec / 1e9);

    return 0;
}