// modeltest.c - test of model_map().
//
// Run `modeltest` from the shell, in a system that was started with the model
// image in memory (`make model.bin`, then `make qemu`). It checks that the
// weights and the tokenizer arrive with the right size and the right bytes,
// then writes to the mapping, which must fault.
//
// Pass: "MODELTEST DONE: 0 failed", then the kernel's kill message, and no
// line that starts with "FAIL". The last step cannot print a result itself,
// because a pass ends the process.

#include "u_common.h"

// stories15M.bin and tokenizer.bin, as printed by tools/pack_model.py
#define WEIGHTS_SIZE 60816028UL
#define WEIGHTS_CRC32 0xf2892ec0UL
#define TOKENIZER_SIZE 433869UL
#define TOKENIZER_CRC32 0x9301f576UL

#define PAGE 4096UL

static int failed;

static void check(int ok, const char* what) {
  printf("%s: %s\r\n", ok ? "ok  " : "FAIL", what);
  if (!ok) failed++;
}

static uint32 crc_table[256];

static void crc_init(void) {
  for (uint32 i = 0; i < 256; i++) {
    uint32 c = i;
    for (int k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
    crc_table[i] = c;
  }
}

// The same CRC-32 as zlib.crc32 in Python.
static uint32 crc32(const uint8* p, uint64 n) {
  uint32 c = 0xffffffffu;
  for (uint64 i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 0xff] ^ (c >> 8);
  return c ^ 0xffffffffu;
}

int main(void) {
  struct model_info info = {nullptr, 0, nullptr, 0};
  int r = model_map(&info);
  check(r == 0, "model_map returns 0");
  if (r != 0) {
    printf("modeltest: no model. Was the system started with model.bin in memory?\r\n");
    printf("MODELTEST DONE: %d failed\r\n", failed);
    return failed;
  }

  printf("modeltest: weights %p, %d bytes; tokenizer %p, %d bytes\r\n",
         (uint64)info.weights, (int)info.weights_size, (uint64)info.tokenizer, (int)info.tokenizer_size);
  check(info.weights != nullptr && info.tokenizer != nullptr, "both addresses are set");
  check(info.weights_size == WEIGHTS_SIZE, "weights size is 60816028");
  check(info.tokenizer_size == TOKENIZER_SIZE, "tokenizer size is 433869");
  check((uint64)info.weights % 4 == 0, "weights address is a multiple of 4 (the engine reads floats)");

  const uint8* w = (const uint8*)info.weights;
  const uint8* t = (const uint8*)info.tokenizer;
  uint64 w_end = (uint64)w + info.weights_size, t_end = (uint64)t + info.tokenizer_size;
  check(w_end <= (uint64)t || t_end <= (uint64)w, "the two files do not overlap");

  if (info.weights_size == WEIGHTS_SIZE && info.tokenizer_size == TOKENIZER_SIZE) {
    // stories15M starts with its config: dim 288, hidden_dim 768, n_layers 6
    const int32* config = (const int32*)info.weights;
    printf("modeltest: config dim %d, hidden_dim %d, n_layers %d\r\n", config[0], config[1], config[2]);
    check(config[0] == 288 && config[1] == 768 && config[2] == 6, "the weights start with the stories15M config");

    crc_init();
    uint64 start_ms = ticks();
    uint32 tc = crc32(t, info.tokenizer_size);
    uint32 wc = crc32(w, info.weights_size);
    printf("modeltest: crc32 weights %p, tokenizer %p (%d ms)\r\n", (uint64)wc, (uint64)tc, (int)(ticks() - start_ms));
    check(tc == TOKENIZER_CRC32, "every tokenizer byte is right (crc32)");
    check(wc == WEIGHTS_CRC32, "every weights byte is right (crc32)");
  }

  // a second call gives the same answer and maps nothing twice
  struct model_info again = {nullptr, 0, nullptr, 0};
  check(model_map(&again) == 0 && again.weights == info.weights && again.tokenizer == info.tokenizer &&
        again.weights_size == info.weights_size && again.tokenizer_size == info.tokenizer_size,
        "a second model_map gives the same addresses and sizes");
  check(model_map(nullptr) == -1, "model_map(null) returns -1");
  check(model_map((struct model_info*)0x7000000000UL) == -1, "model_map with an unmapped pointer returns -1");

  // the heap still works next to the mapping
  uint8* brk = sbrk(PAGE);
  check(brk != SBRK_FAILED, "sbrk still works after model_map");
  if (brk != SBRK_FAILED) {
    brk[0] = 7;
    check(brk[0] == 7, "the new heap page is usable");
  }

  printf("MODELTEST DONE: %d failed\r\n", failed);
  printf("modeltest: now writing to the weights; the kernel must kill this process\r\n");
  *(volatile uint8*)info.weights = 0;
  printf("FAIL: wrote to the model with no fault (it must be mapped read-only)\r\n");
  return failed + 1;
}
