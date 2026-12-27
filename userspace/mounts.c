#include <stdio.h>

int main(void) {
    FILE *f = fopen("1:/mounts", "r");

    if (!f) {
        perror("mounts");
        
        return 1;
    }

    int c;

    while ((c = fgetc(f)) != EOF)
        putchar(c);

    fclose(f);

    return 0;
}