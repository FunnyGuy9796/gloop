#include <stddef.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/gloop.h>
#include <sys/wait.h>
#include <sys/types.h>

int main(int argc, char **argv, char **envp) {
    printf("welcome to %s\n", "gloop");
    
    char *args[] = { "test", NULL };
    char *env[] = { NULL };

    pid_t test = spawn("0:/bin/test", args, env);

    if (test < 0)
        perror("spawn");

    for (;;) {
        if (wait(&test) < 0)
            sleep(1);
    }

    return 0;
}