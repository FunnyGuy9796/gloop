#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/gloop.h>
#include <sys/wait.h>
#include <errno.h>

#define MAX_ARGS 32

static void prompt() {
    char cwd[256];

    if (getcwd(cwd, sizeof(cwd)))
        printf("%s> ", cwd);
    else
        printf("> ");
        
    fflush(stdout);
}

static int parse_line(char *line, char *args[]) {
    int argc = 0;

    for (char *tok = strtok(line, " \t"); tok; tok = strtok(NULL, " \t")) {
        if (argc == MAX_ARGS)
            return -1;

        args[argc++] = tok;
    }

    args[argc] = NULL;
    
    return argc;
}

static bool find_command(const char *cmd, char *out, size_t size) {
    struct stat st;

    if (strchr(cmd, '/') || strchr(cmd, ':')) {
        int n = snprintf(out, size, "%s", cmd);

        return n >= 0 && (size_t)n < size && stat(out, &st) == 0;
    }

    const char *path = getenv("PATH");

    while (path && *path) {
        size_t len = strcspn(path, ";");

        if (len) {
            int n = snprintf(out, size, "%.*s/%s", (int)len, path, cmd);

            if (n >= 0 && (size_t)n < size && stat(out, &st) == 0 && S_ISREG(st.st_mode))
                return true;
        }

        path += len;

        if (*path == ';')
            path++;
    }

    return false;
}

int main(int argc, char **argv, char **envp) {
    char line[256], full[256];

    for (;;) {
        prompt();

        if (!fgets(line, sizeof(line), stdin)) {
            if (ferror(stdin)) {
                perror("read");

                return EXIT_FAILURE;
            }

            clearerr(stdin);
            putchar('\n');

            continue;
        }

        line[strcspn(line, "\n")] = 0;

        if (line[0] == '\0')
            continue;
        
        char *args[MAX_ARGS + 1];
        int count = parse_line(line, args);

        if (count == 0)
            continue;

        if (count < 0) {
            printf("too many arguments\n");

            continue;
        }

        if (strcmp(args[0], "cd") == 0) {
            if (count > 2) {
                printf("cd: too many arguments\n");

                continue;
            }

            const char *dir = count > 1 ? args[1] : getenv("HOME");

            if (!dir)
                printf("cd: HOME not set\n");
            else if (chdir(dir) != 0)
                perror("cd");
            
            continue;
        }

        if (!find_command(args[0], full, sizeof(full))) {
            printf("unknown command: %s\n", args[0]);

            continue;
        }

        pid_t pid = spawn(full, args, envp);
        int status;

        if (pid < 0)
            printf("failed to spawn %s\n", full);
        else if (waitpid(pid, &status, 0) < 0)
            perror("waitpid");
    }
}