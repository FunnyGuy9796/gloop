#ifndef KDIRENT_H

#include <stdint.h>

struct kdirent {
    uint64_t ino;
    uint32_t type;
    char name[256];
};

#endif