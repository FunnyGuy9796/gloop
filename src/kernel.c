#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <limine.h>
#include "responses.h"
#include "misc.h"
#include "output/fb.h"
#include "output/psf.h"
#include "output/serial.h"
#include "output/fbcon.h"
#include "memory/gdt.h"
#include "memory/ist.h"
#include "memory/pmm.h"
#include "memory/paging.h"
#include "memory/kheap.h"
#include "input/idt.h"
#include "input/lapic.h"
#include "multi/kstack.h"
#include "multi/threads.h"
#include "multi/smp.h"
#include "multi/tlb.h"
#include "userspace/userspace.h"
#include "fs/vfs.h"
#include "fs/tarfs.h"
#include "fs/devfs.h"
#include "time.h"
#include "devices/kbd.h"

struct limine_responses responses;
static struct kstack boot_stack;
volatile uint64_t ticks;

__attribute__((used, section(".limine_requests")))
static volatile uint64_t limine_base_revision[] = LIMINE_BASE_REVISION(6);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request fb_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request mmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_executable_address_request exec_addr_request = {
    .id = LIMINE_EXECUTABLE_ADDRESS_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_module_request mods_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_mp_request mp_request = {
    .id = LIMINE_MP_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t limine_requests_start_marker[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t limine_requests_end_marker[] = LIMINE_REQUESTS_END_MARKER;

static void kmain() __attribute__((noreturn));

static void sse_init() {
    uint64_t cr0, cr4;

    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));

    cr0 &= ~(1ULL << 2);
    cr0 |= (1ULL << 1) | (1ULL << 5);
    
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0));

    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));

    cr4 |= (1ULL << 9) | (1ULL << 10);
    
    __asm__ volatile ("mov %0, %%cr4" : : "r"(cr4));
}

void kinit() {
    if (LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision) == false)
        goto end;

    if (hhdm_request.response == NULL || hhdm_request.response->offset == 0)
        goto end;

    if (fb_request.response == NULL || fb_request.response->framebuffer_count < 1)
        goto end;
    
    if (mmap_request.response == NULL || exec_addr_request.response == NULL)
        goto end;
    
    if (mods_request.response == NULL || mods_request.response->module_count < 1)
        goto end;
    
    if (mp_request.response == NULL || mp_request.response->cpu_count < 1)
        goto end;
    
    responses.hhdm = hhdm_request.response;
    responses.fb = fb_request.response;
    responses.mmap = mmap_request.response;
    responses.exec_addr = exec_addr_request.response;
    responses.mods = mods_request.response;
    responses.mp = mp_request.response;
    
    serial_init();
    serial_write("\033[2J\033[H");

    gdt_init();
    idt_init();
    pmm_init();
    paging_init();
    kheap_init();
    
    if (lapic_init() != 0)
        goto end;

    if (fb_init() != 0)
        goto end;

    if (kstack_alloc(&boot_stack, 0) != 0)
        goto end;
    
    sse_init();
    ist_init();
    tss_set_kernel_stack(boot_stack.top);

    __asm__ volatile (
        "mov %0, %%rsp\n"
        "xor %%ebp, %%ebp\n"
        "call *%1\n"
        :: "r"(boot_stack.top), "r"(kmain)
        : "memory"
    );

    __builtin_unreachable();

end:
    for (;;)
        __asm__ volatile ("hlt" ::: "memory");
}

static void timer_tick(struct interrupt_frame *f) {
    (void)f;
    
    uint64_t flags = sched_lock();
    struct cpu *cpu = this_cpu();

    if (cpu->id == 0) {
        ticks++;

        for (struct thread *t = sleepq.head, *nx; t; t = nx) {
            nx = t->next;

            if (ticks >= t->wake_tick) {
                sleepq_remove(t);
                runq_push(t);
            }
        }
    }
    
    struct thread *curr = cpu->curr_thread;

    if (curr = cpu->idle_thread ? runq_check() : --curr->timeslice == 0)
        schedule();

    sched_unlock(flags);
}

static void kmain() {
    scheduler_init(&boot_stack);

    irq_register(0x20, timer_tick);
    lapic_timer_calibrate();
    lapic_timer_start(0x20, TIMER_HZ);
    time_init();

    ioapic_init(IOAPIC_DEFAULT_PHYS);

    uint8_t apic_id = lapic_read(0x20) >> 24;
    uint8_t bsp_apic_id = lapic_read(LAPIC_ID) >> 24;

    ioapic_route(1, 0x21, apic_id);

    if (!kbd_init())
        panic("failed to initialize PS/2 keyboard");
    
    ioapic_route(1, 0x21, bsp_apic_id);
    kbd_flush();
    kbd_cmd(0x20);

    int cfg = kbd_read_data();

    kbd_cmd(0x60);
    kbd_data(cfg | 0x01);
    irq_register(0x21, kbd_isr);
    syscall_init();
    vfs_init();
    devfs_init();

    struct limine_file *initrd = responses.mods->modules[0];
    struct tar_img img = { .base = initrd->address, .size = initrd->size };

    if (vfs_mount(0, &tarfs_type, &img) != 0)
        panic("failed to mount initrd");
    
    if (vfs_mount(1, &devfs_type, NULL) != 0)
        panic("failed to mount devfs");

    if (psf2_init("0:/share/font.psf") != 0)
        panic("failed to load PSF file");

    fbcon_init();
    
    size_t size;
    char *init = vfs_read("0:/bin/init", &size);

    if (!init)
        panic("failed to read 0:/bin/init");
    
    char *argv[] = { "init", "-v", NULL };
    char *envp[] = { "PATH=0:/bin", "HOME=2:/", NULL };
    struct process *ip = proc_create(init, size, "0:/bin/init", argv, envp, NULL, NULL);

    if (!ip)
        panic("failed to create init process");
    
    kfree(init);

    init_pid = ip->pid;
    init_proc = ip;

    tlb_init();
    tlb_cpu_ready();
    smp_init();

    __asm__ volatile ("sti");

    for (;;) {
        thread_reap();

        __asm__ volatile ("hlt" ::: "memory");
    }
}