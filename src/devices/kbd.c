#include <stdint.h>
#include "kbd.h"
#include "../output/serial.h"
#include "../multi/threads.h"
#include "../misc.h"
#include "../errno.h"

#define PS2_DATA 0x60
#define PS2_CMD  0x64
#define KBD_BUF_SIZE 256

static uint8_t kbd_buf[KBD_BUF_SIZE];
static uint32_t kbd_head;
static uint32_t kbd_tail;
static struct thread *kbd_waiter = NULL;

static bool wait_write() {
    for (int i = 0; i < 100000; i++)
        if (!(inb(PS2_CMD) & 0x02))
            return true;

    return false;
}

static bool kbd_buffer_empty() {
    return __atomic_load_n(&kbd_head, __ATOMIC_ACQUIRE) ==
           __atomic_load_n(&kbd_tail, __ATOMIC_RELAXED);
}

static void kbd_wake() {
    struct thread *t = kbd_waiter;

    if (!t)
        return;

    kbd_waiter = NULL;

    sleepq_remove(t);
    runq_push(t);
}

int kbd_wait() {
    uint64_t flags = irq_save();

    while (kbd_buffer_empty()) {
        if (kbd_waiter) {
            irq_restore(flags);

            return -EBUSY;
        }

        kbd_waiter = curr_thread;
        curr_thread->wake_tick = UINT64_MAX;

        sleepq_push(curr_thread);
        schedule();
    }

    irq_restore(flags);

    return 0;
}

void kbd_cancel_wait(struct thread *t) {
    if (kbd_waiter == t)
        kbd_waiter = NULL;
}

int kbd_read_data() {
    for (int i = 0; i < 100000; i++)
        if (inb(PS2_CMD) & 0x01) return inb(PS2_DATA);

    return -1;
}

void kbd_cmd(uint8_t c) {
    if (wait_write())
        outb(PS2_CMD, c);
}

void kbd_data(uint8_t d) {
    if (wait_write())
        outb(PS2_DATA, d);
}

void kbd_flush() {
    for (int i = 0; i < 32 && (inb(PS2_CMD) & 1); i++)
        inb(PS2_DATA);
}

bool kbd_init() {
    kbd_cmd(0xad);
    kbd_cmd(0xa7);
    kbd_flush();

    kbd_cmd(0x20);

    int cfg = kbd_read_data();

    if (cfg < 0)
        return false;

    cfg &= ~0x03;
    cfg |= 0x40;
    
    kbd_cmd(0x60);
    kbd_data(cfg);
    kbd_cmd(0xaa);
    
    if (kbd_read_data() != 0x55)
        return false;

    kbd_cmd(0x60);
    kbd_data(cfg);
    kbd_cmd(0xab);
    
    if (kbd_read_data() != 0x00)
        return false;

    kbd_cmd(0xae);
    kbd_data(0xff);
    
    if (kbd_read_data() != 0xfa)
        return false;
    
    int r = -1;

    for (int i = 0; i < 100 && r < 0; i++)
        r = kbd_read_data();
    
    return r == 0xaa;
}

void kbd_buffer_push(uint8_t sc) {
    uint32_t head = __atomic_load_n(&kbd_head, __ATOMIC_RELAXED);
    uint32_t tail = __atomic_load_n(&kbd_tail, __ATOMIC_ACQUIRE);

    if (head - tail == KBD_BUF_SIZE)
        return;

    kbd_buf[head & (KBD_BUF_SIZE - 1)] = sc;

    __atomic_store_n(&kbd_head, head + 1, __ATOMIC_RELEASE);
}

bool kbd_buffer_pop(uint8_t *sc) {
    uint32_t tail = __atomic_load_n(&kbd_tail, __ATOMIC_RELAXED);
    uint32_t head = __atomic_load_n(&kbd_head, __ATOMIC_ACQUIRE);

    if (head == tail)
        return false;

    *sc = kbd_buf[tail & (KBD_BUF_SIZE - 1)];

    __atomic_store_n(&kbd_tail, tail + 1, __ATOMIC_RELEASE);

    return true;
}

void kbd_isr(struct interrupt_frame *f) {
    uint8_t sc = inb(PS2_DATA);
    
    kbd_buffer_push(sc);
    kbd_wake();
}