#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <string.h>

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

    void *back = malloc(st.st_size);

    if (!back)
        return 1;
    
    memset(back, 0xff, st.st_size);

    size_t done = 0;

    while (done < (size_t)st.st_size) {
        ssize_t n = write(fb_fd, (char *)back + done, st.st_size - done);

        if (n <= 0) {
            perror("write");

            break;
        }

        done += n;
    }

    free(back);

    return 0;
}