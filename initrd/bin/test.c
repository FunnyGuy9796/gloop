#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

int main(int argc, char **argv, char **envp) {
    printf("this is a second userspace process spawned from the first one\n");

    return 0;
}