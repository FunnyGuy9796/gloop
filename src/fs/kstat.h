#ifndef KSTAT_H
#define KSTAT_H

#include <stdint.h>

enum vnode_type { V_FILE, V_DIR, V_DEV };

struct kstat {
    uint64_t ino;
    uint64_t size;
    uint32_t type;
    uint32_t pad;
};

#endif