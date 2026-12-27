#include <dirent.h>
#include <stdio.h>
#include <errno.h>

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : ".";
    DIR *dir = opendir(path);

    if (!dir) {
        if (errno == ENOTDIR) {
            puts(path);

            return 0;
        }

        perror(path);

        return 1;
    }

    struct dirent *e;

    while ((e = readdir(dir)))
        puts(e->d_name);

    closedir(dir);

    return 0;
}