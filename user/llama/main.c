// llama: the inference engine as a Sundial OS program.
//
// Run `llama` from the shell, in a system started with the model image in
// memory (`make model.bin`, then `make qemu`). It asks for a prompt, then
// prints the prompt and the story the model continues it with, then the time
// it took. An empty line uses the default prompt.
//
// This is engine/host/main.c without argv and stdio. All output goes through
// the engine's platform layer (engine/platform/sundial.c).
//
// Exit status: 0, or the number of the step that failed (1 to 5).

#include "forward.h"
#include "model.h"
#include "platform.h"
#include "tokenizer.h"
#include "types.h"

// The prompt of the reference run (engine/tools/dump_reference.py), so the
// output can be compared with ref/greedy.txt from the host.
static const char default_prompt[] = "Once upon a time, there was a little";

// encode returns at most two more tokens than the prompt has chars
#define MAX_PROMPT_LEN_CHARS (MAX_INPUT_LEN_TOKENS - 2)

static char prompt[MAX_PROMPT_LEN_CHARS + 1];

// read() of the Sundial user library (user/lib/u_syscalls.h). Declared here
// because that header and the engine's types.h define the same type names.
int64_t read(int fd, void* buf, uint64_t n);
#define STDIN 0

static int text_len(const char* s) {
  int n = 0;
  while (s[n] != '\0') n++;
  return n;
}

static void print(const char* s) {
  plat_print_text(s, text_len(s));
}

static void print_number(uint64_t n) {
  char digits[21];
  int i = 20;
  digits[i] = '\0';
  do {
    digits[--i] = (char) ('0' + n % 10);
    n /= 10;
  } while (n > 0);
  print(&digits[i]);
}

// Read one line from the keyboard into `prompt`, with echo and backspace.
// Programs get no arguments in Sundial OS (spawn passes none), so the prompt
// is typed here. Returns the number of characters.
static int read_prompt(void) {
  int len = 0;
  char ch;
  print("prompt> ");
  while (read(STDIN, &ch, 1) == 1) {
    if (ch == '\r' || ch == '\n') {
      break;
    } else if (ch == 0x08 || ch == 0x7f) {
      if (len > 0) {
        len--;
        print("\b \b");
      }
    } else if (ch >= ' ' && ch <= '~' && len < MAX_PROMPT_LEN_CHARS) {
      prompt[len++] = ch;
      plat_print_text(&ch, 1);
    }
  }
  print("\n");

  if (len == 0) {
    for (len = 0; default_prompt[len] != '\0'; len++) prompt[len] = default_prompt[len];
  }
  prompt[len] = '\0';
  return len;
}

int main(void) {
  read_prompt();

  uint64_t start_ns = plat_get_time_ns();

  const void* weights;
  uint64_t weights_size = plat_locate_weights(&weights);
  if (weights_size == 0) {
    print("llama: could not find the weights (was the system started with model.bin?)\n");
    return 1;
  }

  llama_2_model_t model;
  if (load_llama_2_model(weights, weights_size, &model) != 0) {
    print("llama: could not load the model\n");
    return 2;
  }

  const void* tokenizer_file;
  uint64_t tokenizer_size = plat_locate_tokenizer(&tokenizer_file);
  if (tokenizer_size == 0) {
    print("llama: could not find the tokenizer\n");
    return 3;
  }

  tokenizer_t tokenizer;
  uint32 vocab_size = model.model_config.generic_model_config.vocab_size;
  if (load_tokenizer(tokenizer_file, tokenizer_size, vocab_size, &tokenizer) != 0) {
    print("llama: could not load the tokenizer\n");
    return 4;
  }

  uint64_t loaded_ns = plat_get_time_ns();

  print(prompt);
  if (llama_infer_from_text(prompt, &model, tokenizer) != 0) {
    print("\nllama: inference failed\n");
    return 5;
  }

  uint64_t done_ns = plat_get_time_ns();
  print("\nllama: load ");
  print_number((loaded_ns - start_ns) / 1000000);
  print(" ms, generate ");
  print_number((done_ns - loaded_ns) / 1000000);
  print(" ms\n");
  return 0;
}
