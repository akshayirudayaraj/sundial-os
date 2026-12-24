#include "elf.h"
#include <stdint.h>

#include "kalloc.h"
#include "memlayout.h"
#include "printf.h"
#include "types.h"
#include "utils.h"
#include "limits.h"
#include "proc.h"
#include "aarch64.h"
#include "mm.h"
#include "vm/cache.h"
#include "vm/mmu_init.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_map.h"
#include "vm/mmu_regs.h"

void print_elf_header(const struct elf_header* ehdr) {
  printf("ELF header:\r\n");

  // Print magic number
  printf("\tMagic:\t\t\t");
  for (int i = 0; i < EI_NIDENT; ++i) {
    printf("%x ", ehdr->e_ident[i]);
  }
  printf("\r\n");

  // Print class
  printf("\tClass:\t\t\t");
  switch (ehdr->e_ident[EI_CLASS]) {
    case ELFCLASSNONE: {
      printf("Invalid");
      break;
    }
    case ELFCLASS32: {
      printf("ELF32");
      break;
    }
    case ELFCLASS64: {
      printf("ELF64");
      break;
    }
    default: {
      printf("Unsupported");
    }
  }
  printf("\r\n");

  // Print Data
  printf("\tData:\t\t\t");
  switch (ehdr->e_ident[EI_DATA]) {
    case ELFDATANONE: {
      printf("Invalid");
      break;
    }
    case ELFDATA2LSB: {
      printf("Two's complement, little endian");
      break;
    }
    case ELFDATA2MSB: {
      printf("Two's complement, big endian");
      break;
    }
    default: {
      printf("Unsupported");
    }
  }
  printf("\r\n");

  // Print version
  printf("\tVersion:\t\t");
  switch (ehdr->e_ident[EI_VERSION]) {
    case EV_NONE: {
      printf("%c (invalid)", '0' + EV_NONE);
      break;
    }
    case EV_CURRENT: {
      printf("%c (current)", '0' + EV_CURRENT);
      break;
    }
    default: {
      printf("Unsupported");
    }
  }
  printf("\r\n");

  // Print type
  printf("\tType:\t\t\t");
  switch (ehdr->e_type) {
    case ET_NONE: {
      printf("No file type");
      break;
    }
    case ET_REL: {
      printf("REL (Relocatable file)");
      break;
    }
    case ET_EXEC: {
      printf("EXEC (Executable file)");
      break;
    }
    case ET_DYN: {
      printf("DYN (Shared object file)");
      break;
    }
    case ET_CORE: {
      printf("CORE (Core file)");
      break;
    }
    case ET_LOPROC: {
      printf("LOPROC (Processor-specific)");
      break;
    }
    case ET_HIPROC: {
      printf("HIPROC (Processor-specific)");
      break;
    }
    default: {
      printf("Unsupported");
    }
  }
  printf("\r\n");

  // Print machine
  printf("\tMachine:\t\t");
  switch (ehdr->e_machine) {
    case ET_NONE: {
      printf("No machine");
      break;
    }
    case EM_M32: {
      printf("AT&T WE 32100");
      break;
    }
    case EM_SPARC: {
      printf("SPARC");
      break;
    }
    case EM_386: {
      printf("Intel architecture");
      break;
    }
    case EM_68K: {
      printf("Motorola 68000");
      break;
    }
    case EM_88K: {
      printf("Motorola 88000");
      break;
    }
    case EM_860: {
      printf("Intel 80860");
      break;
    }
    case EM_MIPS: {
      printf("MIPS RS3000 Big-Endian");
      break;
    }
    case EM_MIPS_RS4_BE: {
      printf("MIPS RS4000 Big-Endian");
      break;
    }
    case EM_AARCH64: {
      printf("AArch64");
      break;
    }
    default: {
      printf("Reserved for future use");
    }
  }
  printf("\r\n");

  // Print entry
  printf("\tEntry point address:\t%p\r\n", (uint64)ehdr->e_entry);

  // Print program headers
  printf("\nProgram headers:\r\n");
  for (int i = 0, offset = ehdr->e_phoff; i < ehdr->e_phnum;
       ++i, offset += sizeof(struct elf_prog_header)) {
    print_elf_prog_header((struct elf_prog_header*)((char*)ehdr + offset));
  }
}

void print_elf_prog_header(const struct elf_prog_header* ephdr) {
  // Print segment type
  switch (ephdr->p_type) {
    case PT_NULL: {
      printf("\t- Unused segment");
      break;
    }
    case PT_LOAD: {
      printf("\t- Loadable segment");
      break;
    }
    case PT_DYNAMIC: {
      printf("\t- Dynamic linking information segment");
      break;
    }
    case PT_INTERP: {
      printf("\t- Path name to an interpreter");
      break;
    }
    case PT_NOTE: {
      printf("\t- Auxiliary information segment");
      break;
    }
    case PT_SHLIB: {
      printf("\t- Unspecified segment");
      break;
    }
    case PT_PHDR: {
      printf("\t- Program header segment");
      break;
    }
    case PT_LOPROC:
    case PT_HIPROC: {
      printf("\t- Processor-specific segment");
      break;
    }
    default: {
      printf("\t- Unsupported segment type");
    }
  }

  printf(": ");

  // Print offset + size
  printf("%x -- %x (%d)\r\n", ephdr->p_offset,
         ephdr->p_offset + ephdr->p_filesz, ephdr->p_filesz);
}

uintptr_t build_newproc_saved_context(void* next_instruction, struct proc* p) {
  _Static_assert(sizeof(context_t) == S_FRAME_SIZE, "context_t must be S_FRAME_SIZE");

  // allocate region on stack to restore context from and zero it
  uintptr_t ksp = p->kernel_stack_ptr - sizeof(context_t);
  memzero((void*) ksp, S_FRAME_SIZE);

  // copy pc and pstate into context region
  int GENERAL_REG_MEMORY_END = 248;

  uintptr_t pc = (uintptr_t) (next_instruction);
  memcpy((void*) ksp + GENERAL_REG_MEMORY_END, (void*) &pc, sizeof(uintptr_t));

  uintptr_t pstate = SPSR_USER;
  memcpy((void*) ksp + GENERAL_REG_MEMORY_END + sizeof(uintptr_t), (void*) &pstate, sizeof(uintptr_t));

  uintptr_t user_sp = USER_STACK_TOP; // works since pid = slot index, add guard page
  memcpy((void*) ksp + GENERAL_REG_MEMORY_END + 2 * sizeof(uintptr_t), (void*) &user_sp, sizeof(uintptr_t));

  return ksp;
}

uintptr_t build_newproc_saved_context_thread(void* next_instruction, struct proc* p, void* first_reg_val) {
  _Static_assert(sizeof(context_t) == S_FRAME_SIZE, "context_t must be S_FRAME_SIZE");

  // allocate region on stack to restore context from and zero it
  uintptr_t ksp = p->kernel_stack_ptr - sizeof(context_t);
  memzero((void*) ksp, S_FRAME_SIZE);

  // put func arg in x0
  int FP_LR_OFFSET = 16;
  memcpy((void*) ksp + FP_LR_OFFSET, (void*) &first_reg_val, sizeof(int64));

  // copy pc and pstate into context region
  int GENERAL_REG_MEMORY_END = 248;

  uintptr_t pc = (uintptr_t) (next_instruction);
  memcpy((void*) ksp + GENERAL_REG_MEMORY_END, (void*) &pc, sizeof(uintptr_t));

  uintptr_t pstate = SPSR_USER;
  memcpy((void*) ksp + GENERAL_REG_MEMORY_END + sizeof(uintptr_t), (void*) &pstate, sizeof(uintptr_t));

  uintptr_t user_sp = USER_STACK_TOP - p->pid * (USER_STACK_SIZE + PAGE_SIZE); // works since pid = slot index, add guard page
  memcpy((void*) ksp + GENERAL_REG_MEMORY_END + 2 * sizeof(uintptr_t), (void*) &user_sp, sizeof(uintptr_t));

  return ksp;
}

int load_elf_into_proc(struct elf_header* ehdr, struct proc* p) {
  // Parse ELF header
  if (ehdr->e_ident[EI_MAG0] != ELFMAG0 || ehdr->e_ident[EI_MAG1] != ELFMAG1 ||
      ehdr->e_ident[EI_MAG2] != ELFMAG2 || ehdr->e_ident[EI_MAG3] != ELFMAG3) {
    return -1;
  }

  // Sanity checks
  if (ehdr->e_ident[EI_CLASS] != ELFCLASS64) {
    return -1;
  }
  if (ehdr->e_ident[EI_DATA] != ELFDATA2LSB) {
    return -1;
  }
  if (ehdr->e_machine != EM_AARCH64) {
    return -1;
  };

  pagetable_t proc_pt = pt_create();
  if (proc_pt == nullptr) return -1;

  if (mmu_map_kernel(proc_pt) < 0) {
    pagetable_destroy(proc_pt);
    return -1;
  }

  // Load program headers in memory
  bool found = false;
  struct elf_prog_header* ph;

  uintptr_t last_program_va = USER_MIN_VA;

  for (int i = 0, offset = ehdr->e_phoff; i < ehdr->e_phnum;
       ++i, offset += sizeof(struct elf_prog_header)) {
    ph = (struct elf_prog_header*)((char*)ehdr + offset);

    // Only load loadable segments
    if (ph->p_type != PT_LOAD) {
      continue;
    }

    // Sanity checks
    if (ph->p_memsz < ph->p_filesz) {
      pagetable_destroy(proc_pt);
      return -1;
    }
    
    if (ph->p_vaddr + ph->p_memsz < ph->p_vaddr) {
      pagetable_destroy(proc_pt);
      return -1;
    }

    if (!(ph->p_vaddr >= USER_MIN_VA && ph->p_vaddr + ph->p_memsz <= USER_CANVAS_BASE)) {
      pagetable_destroy(proc_pt);
      return -1;
    } 

    // W^X: refuse a segment that is both writable and executable
    if ((ph->p_flags & PF_W) && (ph->p_flags & PF_X)) {
      pagetable_destroy(proc_pt);
      return -1;
    }

    uint64 attr = DESC_RODATA_PAGE_ATTR;
    if (ph->p_flags & PF_X) attr = DESC_CODE_PAGE_ATTR;
    if (ph->p_flags & PF_W) attr = DESC_DATA_PAGE_ATTR;

    found = true;

    void* src = (char*)ehdr + ph->p_offset;
    virt_addr_t dest = ph->p_vaddr;

    virt_addr_t start = PAGE_ALIGN_DOWN(ph->p_vaddr);
    virt_addr_t end = PAGE_ALIGN_UP(ph->p_vaddr + ph->p_memsz);
    last_program_va = end > last_program_va ? end : last_program_va; // for heap

    if (pt_map_va_range_to_fresh_pa_range(proc_pt, start, attr, end - start) < 0) {
      pagetable_destroy(proc_pt);
      return -1;
    }

    int res = copy_to_address_space(proc_pt, dest, src, ph->p_filesz);
    if (res < 0) {
      pagetable_destroy(proc_pt);
      return res;
    }

    if (ph->p_flags & PF_X) {
      for (uint64 a = PAGE_ALIGN_DOWN(ph->p_vaddr); a < end; a += PAGE_SIZE) {
        uint64 kalloc_phys_a;
        int res = pt_translate_va(proc_pt, a, &kalloc_phys_a);
        if (res < 0) {
          pagetable_destroy(proc_pt);
          return res;
        }

        sync_dcache_icache(mmu_pa_to_ptr(kalloc_phys_a), PAGE_SIZE);
      }
    }
  }

  p->shared_state->heap_start = last_program_va;
  p->shared_state->heap_break = last_program_va;

  virt_addr_t start = PAGE_ALIGN_DOWN(USER_STACK_TOP - USER_STACK_SIZE);
  
  if (pt_map_va_range_to_fresh_pa_range(proc_pt, start, DESC_DATA_PAGE_ATTR, USER_STACK_SIZE) < 0) {
    pagetable_destroy(proc_pt);
    return -1;
  }

  if (!found) {
    pagetable_destroy(proc_pt);
    return -1;
  }

  p->shared_state->top_level_pt = proc_pt;

  return 0;
}