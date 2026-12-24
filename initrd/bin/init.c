#include <stddef.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/gloop.h>
#include <sys/wait.h>

int main(int argc, char **argv, char **envp) {
    printf("\x1b[2J\x1b[H");
    printf("welcome to %s\n", "gloop");
    
    char *args[] = {"doom", "-iwad", "0:/share/doom1.wad", NULL};
    char *env[] = { NULL };

    pid_t test = spawn("0:/bin/doomgeneric", args, env);

    if (test < 0)
        perror("spawn");

    for (;;) {
        if (wait(&test) < 0)
            sleep(1);
    }

    return 0;
}