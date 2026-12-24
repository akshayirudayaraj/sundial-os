#ifndef _MODEL_H
#define _MODEL_H

#include "types.h"

// The model image: the weights and the tokenizer of the inference engine,
// packed into one file by tools/pack_model.py. Sundial OS has no file system,
// so the Pi firmware (config.txt: `initramfs model.bin 0x20000000`) or QEMU
// (`-device loader,file=model.bin,addr=0x20000000`) puts the image in memory
// before the kernel starts.

// Physical address of the image. It is outside the kalloc pool
// (KALLOC_BASE to KALLOC_LIMIT), so the page allocator never hands it out.
#define MODEL_PHYS_BASE 0x20000000
#define MODEL_MAX_SIZE 0x08000000  // 128 MiB: more than any model we load
#define MODEL_VIRT_BASE 0x20000000

#define MODEL_MAGIC 0x4c444f4d444e5553  // "SUNDMODL", little-endian
#define MODEL_VERSION 1

// First page of the image. Offsets are from the start of the image and are
// multiples of the page size; sizes are in bytes.
struct model_header {
  uint64 magic;
  uint64 version;
  uint64 total_size;        // header page + both files, each rounded up to a page
  uint64 weights_offset;
  uint64 weights_size;
  uint64 weights_crc32;
  uint64 tokenizer_offset;
  uint64 tokenizer_size;
  uint64 tokenizer_crc32;
};

// What the model_map system call gives the caller (same as in
// user/lib/u_syscalls.h). Addresses are in the caller's address space.
struct model_info {
  const void* weights;
  uint64 weights_size;
  const void* tokenizer;
  uint64 tokenizer_size;
};

#endif // _MODEL_H
