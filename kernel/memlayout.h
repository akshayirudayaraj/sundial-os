// Raspberry Pi 3B (BCM2837 SoC) physical memory layout,
// as defined in official documentation:
// https://www.raspberrypi.org/app/uploads/2012/02/BCM2835-ARM-Peripherals.pdf
//
// except for the following differences:
// - RPi 3 uses a peripheral base address of 0x3F00'0000 rather than
//   0x2000'0000

#ifndef _MEMLAYOUT_H
#define _MEMLAYOUT_H

#define PER_PROC_KERNEL_STACK_START 0x300000

// Peripherals are mapped starting at 0x3F00'0000, giving 1 MB for I/O memory
// Note that the documentation lists addresses starting at 0x7E00'0000. This is
// where the actual ARM hardware has these peripherals, but they are mapped into
// the SoC's address space at 0x3F00'0000
#define PERIPHERALS_BASE 0x3F000000
#define PERIPHERALS_LIMIT 0x3FFFFFFF

// "ARM local peripherals" are those peripherals that sit on the ARM CPU
// itself, rather than on the larger RPi SoC (e.g., the GPIO pins are an SoC
// peripheral, but the per-core timer interrupt routing is an ARM local
// peripheral). They are mapped starting at 0x4000'0000, right above the SoC
// peripherals, and are documented separately from them -- see Appendix B.
#define ARM_LOCAL_PERIPHERALS_BASE 0x40000000
#define ARM_LOCAL_PERIPHERALS_LIMIT 0x4003FFFF  // 256 KiB

// A kernel stack for every process.
#define KSTACK_SIZE 0x4000   // 16 KiB is plenty
#define INITIAL_KERNEL_STACK 0x500000 // keep every stack top 16-byte aligned

// The virtual address where the kernel's "high map" starts. Physical address
// pa appears in the high map at virtual address KERNEL_VIRTUAL_BASE + pa.
// With VM_ENABLED = 1 in the Makefile, the kernel is linked at its high-map
// addresses (see linker-vm.ld, which has its own copy of this number), and
// vm/mmu_boot.S turns on the MMU before kernel_main runs.
//
// 0x8000'0000'0000 has only bit 47 set: it is the middle of the 48-bit range
// that TTBR0_EL1 translates (index 256 in the top-level page table). This
// leaves room in the high map for all of physical memory, well away from the
// low virtual addresses that processes use.
//
// Keep this a plain number (no ULL suffix): boot.S and vm/mmu_boot.S include
// this file.
#define KERNEL_VIRTUAL_BASE 0x800000000000
#define KERNEL_PHYS_TO_VIRT(x) (((uint64)(x)) + KERNEL_VIRTUAL_BASE)
#define KERNEL_VIRT_TO_PHYS(x) (((uint64)(x)) - KERNEL_VIRTUAL_BASE)

// The pool of physical pages that kalloc() hands out: a page-aligned region
// of RAM that collides with nothing else. 128 MiB.
#define KALLOC_BASE 0x10000000   // 256 MiB
#define KALLOC_LIMIT 0x18000000  // 384 MiB

// Project 5: the layout of every process's address space, and a
// region of physical memory with a canvas for each process table entry.
#define USER_MIN_VA 0x10000  // VA where user/procs.ld starts every program
#define USER_CANVAS_BASE 0x10000000
#define USER_STACK_TOP 0x800000000000
#define USER_STACK_SIZE 0x20000

#define CANVASES_BASE 0x2000000

#define CANVAS_SIZE 0x60000

#endif  // _MEMLAYOUT_H
