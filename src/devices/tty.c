#include "tty.h"
#include "../input/idt.h"
#include "../output/fbcon.h"
#include "../../third_party/mlibc/sysdeps/gloop/include/abi-bits/errno.h"
#include "../../third_party/mlibc/abis/gloop/ioctls.h"

struct process *graphics_owner = NULL;

static struct tty tty = {
    .termios = {
        .c_lflag = ICANON | ECHO,
        .c_cc = { [VERASE] = 127, [VKILL] = 21, [VEOF] = 4, [VMIN] = 1 },
    },
};

static void out(const char *s) {
    uint64_t irq = irq_save();

    fbcon_write(s);
    irq_restore(irq);
}

static void push(char c) {
    size_t next = (tty.head + 1) % RBUF_SIZE;

    if (next == tty.tail)
        return;
        
    tty.rbuf[tty.head] = c;
    tty.head = next;
}

static void submit_line() {
    for (size_t i = 0; i < tty.line_len; i++)
        push(tty.line[i]);

    tty.line_len = 0;
}

static void erase_one() {
    if (!tty.line_len)
        return;

    tty.line_len--;

    if (tty.termios.c_lflag & ECHO)
        out("\b \b");
}

static void locked_input(char c) {
    bool canon = tty.termios.c_lflag & ICANON;

    if (canon) {
        if (c == tty.termios.c_cc[VERASE]) {
            erase_one();

            return;
        }

        if (c == tty.termios.c_cc[VKILL]) {
            while (tty.line_len)
                erase_one();

            return;
        }

        if (c == tty.termios.c_cc[VEOF]) {
            if (tty.line_len)
                submit_line();
            else
                push(c);
                
            waitq_wake_all(&tty.readers);

            return;
        }

        if (c != '\n' && (c < 32 || c > 126))
            return;

        if (c != '\n' && tty.line_len >= LINE_MAX_LEN - 1)
            return;
    }

    if ((tty.termios.c_lflag & ECHO) && (c == '\n' || (c >= 32 && c < 127))) {
        char s[2] = { c, 0 };

        out(s);
    }

    if (canon) {
        tty.line[tty.line_len++] = c;

        if (c != '\n')
            return;

        submit_line();
    } else
        push(c);
    
    waitq_wake_all(&tty.readers);
}

void tty_input(char c) {
    uint64_t irq = irq_save();

    spin_lock(&tty.lock);
    locked_input(c);
    spin_unlock(&tty.lock);
    irq_restore(irq);
}

ssize_t tty_read(void *ctx, void *buf, size_t len, uint64_t off) {
    (void)ctx; (void)off;
    char *dst = buf;
    size_t n = 0;

    if (!len)
        return 0;

    uint64_t flags;

    for (;;) {
        flags = sched_lock();

        spin_lock(&tty.lock);

        if (tty.head != tty.tail)
            break;

        spin_unlock(&tty.lock);

        int rc = waitq_sleep(&tty.readers);

        sched_unlock(flags);

        if (rc)
            return rc;
    }

    bool canon = tty.termios.c_lflag & ICANON;

    while (n < len && tty.tail != tty.head) {
        char c = tty.rbuf[tty.tail];

        tty.tail = (tty.tail + 1) % RBUF_SIZE;

        if (canon && c == tty.termios.c_cc[VEOF])
            break;

        dst[n++] = c;

        if (canon && c == '\n')
            break;
    }

    spin_unlock(&tty.lock);
    sched_unlock(flags);

    return n;
}

ssize_t tty_write(void *ctx, const void *buf, size_t len, uint64_t off) {
    (void)ctx; (void)off;
    const char *p = buf;
    char chunk[65];

    for (size_t done = 0; done < len;) {
        size_t n = len - done < 64 ? len - done : 64;

        memcpy(chunk, p + done, n);

        chunk[n] = '\0';

        out(chunk);

        done += n;
    }

    return len;
}

int tty_ioctl(void *ctx, unsigned long req, void *arg) {
    (void)ctx;
    struct termios new;

    switch (req) {
        case TCGETS: {
            uint64_t irq = irq_save();

            spin_lock(&tty.lock);

            new = tty.termios;
            
            spin_unlock(&tty.lock);
            irq_restore(irq);

            return copy_to_user(arg, &new, sizeof new) ? -EFAULT : 0;
        }

        case TCSETS:
        case TCSETSW:
        case TCSETSF: {
            if (copy_from_user(&new, arg, sizeof new))
                return -EFAULT;

            uint64_t irq = irq_save();

            if (req == TCSETSF)
                tty.head = tty.tail = tty.line_len = 0;

            tty.termios = new;

            if (!(new.c_lflag & ICANON) && tty.line_len) {
                submit_line();
                waitq_wake_all(&tty.readers);
            }

            irq_restore(irq);

            return 0;
        }

        case KDSETMODE: {
            int mode = (int)(uintptr_t)arg;

            if (mode != KD_GRAPHICS && mode != KD_TEXT)
                return -EINVAL;

            graphics_owner = mode == KD_GRAPHICS ? current_thread()->owner : NULL;
            
            fbcon_set_graphics(mode == KD_GRAPHICS);

            return 0;
        }
        
        default:
            return -ENOTTY;
    }
}