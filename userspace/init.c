#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/gloop.h>
#include <sys/wait.h>

extern char **environ;

static pid_t start_shell() {
    char *args[] = { "/bin/shell", NULL };
    pid_t pid = spawn(args[0], args, environ);

    if (pid < 0)
        fprintf(stderr, "init: failed to spawn shell\n");
    
    return pid;
}

int main(int argc, char **argv) {
    printf("welcome to %s\n", "gloop");
    
    setenv("PATH", "0:/bin", 0);
    setenv("HOME", "2:/", 0);
    setenv("SHELL", "0:/bin/shell", 0);

    pid_t shell = start_shell();

    for (;;) {
        int status;
        pid_t pid = wait(&status);

        if (pid < 0)
            sleep(1);
        
        if (shell < 0 || pid == shell)
            shell = start_shell();
    }

    return 0;
}