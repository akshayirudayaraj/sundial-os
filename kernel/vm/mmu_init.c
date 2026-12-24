#include "model.h"
#include "mmu_init.h"

#include <stdint.h>

#include "aarch64.h"
#include "drivers/fb.h"
#include "limits.h"
#include "memlayout.h"
#include "utils.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_map.h"
#include "vm/mmu_regs.h"
#include "vm/mmu_switch.h"

pagetable_t kernel_pagetable;

void mmu_init() {
  kernel_pagetable = pt_create();

  if (mmu_map_kernel(kernel_pagetable) < 0) {
    panic("Initial kernel pagetable could not be initialized");
  }

  mmu_switch_pagetable(mmu_ptr_to_pa(kernel_pagetable));

  uint64 sys_control_reg;
  __asm__ volatile("mrs %0, SCTLR_EL1" : "=r"(sys_control_reg));
  __asm__ volatile("msr SCTLR_EL1, %0" : : "r"(sys_control_reg | SCTLR_D_CACHE_ENABLED | SCTLR_I_CACHE_ENABLED));
  __asm__ volatile("isb");
}

// high mapping for kernel pt
int mmu_map_kernel(pagetable_t pagetable) {
  // kernel code
  int kcode_res = pt_map_va_range_to_pa_range(pagetable, (virt_addr_t) kernel_begin, KERNEL_VIRT_TO_PHYS(kernel_begin), 
    DESC_KERN_CODE_PAGE_ATTR, (uintptr_t) text_end - (uintptr_t) kernel_begin);
  if (kcode_res < 0) {
    return kcode_res;
  }

  // kernel rodata
  int krodata_res = pt_map_va_range_to_pa_range(pagetable, (virt_addr_t) text_end, KERNEL_VIRT_TO_PHYS(text_end), 
    DESC_KERN_RODATA_PAGE_ATTR, (uintptr_t) rodata_end - (uintptr_t) text_end);
  if (krodata_res < 0) {
    return krodata_res;
  }

  // kernel data, bss
  int kdata_res = pt_map_va_range_to_pa_range(pagetable, (virt_addr_t) rodata_end, KERNEL_VIRT_TO_PHYS(rodata_end), 
    DESC_KERN_DATA_PAGE_ATTR, (uintptr_t) elf_executables_begin - (uintptr_t) rodata_end);
  if (kdata_res < 0) {
    return kdata_res;
  }

  // kernel embedded progs
  int kembedded_progs_res = pt_map_va_range_to_pa_range(pagetable, (virt_addr_t) elf_executables_begin, KERNEL_VIRT_TO_PHYS(elf_executables_begin), 
    DESC_KERN_RODATA_PAGE_ATTR, (uintptr_t) kernel_image_end - (uintptr_t) elf_executables_begin);
  if (kembedded_progs_res < 0) {
    return kembedded_progs_res;
  }

  // per proc kernel stacks
  uintptr_t proc_kstacks_base = PER_PROC_KERNEL_STACK_START - (KSTACK_SIZE * N_PROC);
  int kstacks_res = pt_map_va_range_to_pa_range(pagetable, KERNEL_PHYS_TO_VIRT(proc_kstacks_base), 
    proc_kstacks_base, DESC_KERN_DATA_PAGE_ATTR, (uintptr_t) KSTACK_SIZE * N_PROC);
  if (kstacks_res < 0) {
    return kstacks_res;
  }

  // kernel stack
  int kstack_res = pt_map_va_range_to_pa_range(pagetable, KERNEL_PHYS_TO_VIRT(PER_PROC_KERNEL_STACK_START), 
    PER_PROC_KERNEL_STACK_START, DESC_KERN_DATA_PAGE_ATTR, INITIAL_KERNEL_STACK - PER_PROC_KERNEL_STACK_START);
  if (kstack_res < 0) {
    return kstack_res;
  }

  // canvases
  int canvases_res = pt_map_va_range_to_pa_range(pagetable, KERNEL_PHYS_TO_VIRT(CANVASES_BASE), 
    CANVASES_BASE, DESC_KERN_DATA_PAGE_ATTR, N_PROC * CANVAS_SIZE);
  if (canvases_res < 0) {
    return canvases_res;
  }

  // kalloc pool
  int kalloc_res = pt_map_va_range_to_pa_range(pagetable, KERNEL_PHYS_TO_VIRT(KALLOC_BASE), KALLOC_BASE, 
    DESC_KERN_DATA_PAGE_ATTR, KALLOC_LIMIT - KALLOC_BASE);
  if (kalloc_res < 0) {
    return kalloc_res;
  }

  // header page of the model image (model.h): the kernel only reads the header
  int model_res = pt_map_va_range_to_pa_range(pagetable, KERNEL_PHYS_TO_VIRT(MODEL_PHYS_BASE), MODEL_PHYS_BASE,
    DESC_KERN_RODATA_PAGE_ATTR, PAGE_SIZE);
  if (model_res < 0) {
    return model_res;
  }

  // framebuffer
  uintptr_t virt_fb_location = (uintptr_t) fb_get_info()->pixels;
  uint64 fb_size = fb_get_info()->pitch * fb_get_info()->height * 2;
  int fb_res = pt_map_va_range_to_pa_range(pagetable, virt_fb_location, KERNEL_VIRT_TO_PHYS(virt_fb_location), 
    DESC_FB_PAGE_ATTR, fb_size);
  if (fb_res < 0) {
    return fb_res;
  }

  // MMIO, SoC peripherals
  int mmio_soc_res = pt_map_va_range_to_pa_range(pagetable, PERIPHERALS_BASE, PERIPHERALS_BASE, 
    DESC_DEV_PAGE_ATTR, (PERIPHERALS_LIMIT + 0x1) - PERIPHERALS_BASE);
  if (mmio_soc_res < 0) {
    return mmio_soc_res;
  }

  // MMIO, ARM peripherals
  int mmio_arm_res = pt_map_va_range_to_pa_range(pagetable, ARM_LOCAL_PERIPHERALS_BASE, ARM_LOCAL_PERIPHERALS_BASE, 
    DESC_DEV_PAGE_ATTR, (ARM_LOCAL_PERIPHERALS_LIMIT + 0x1) - ARM_LOCAL_PERIPHERALS_BASE);
  if (mmio_arm_res < 0) {
    return mmio_arm_res;
  }

  return 0;
}