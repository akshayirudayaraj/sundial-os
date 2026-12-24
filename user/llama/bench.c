// llamabench: speed of the inference engine on Sundial OS.
//
// Run `llamabench` from the shell, in a system started with the model image
// in memory. It needs no input. It measures:
//
//   1. matrix_vector_product on the four matrix shapes of the model, with the
//      real weights. Each result is compared with a plain scalar loop in this
//      file, so a faster matmul (NEON, threads) also shows that it is right.
//   2. The forward pass, and the token the model picks (the same for every
//      correct build). An engine without a KV cache runs one full pass at 8,
//      16, 32 and 64 tokens. An engine with one (BENCH_HAS_KV_CACHE, set by
//      the Makefile) runs the same 64 tokens one position at a time.
//   3. With a KV cache only: the run that `llama` does, 100 new tokens after
//      the default prompt, with the time to the first token.
//
// Times come from plat_get_time_ns, which has 1 ms steps on Sundial OS, so
// every measurement runs many times. Run it before and after a change and
// compare the lines.

#include "forward.h"
#include "model.h"
#include "ops.h"
#include "platform.h"
#include "tokenizer.h"
#include "types.h"
#include "utils.h"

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

// Prints `n`, right-aligned in `width` columns.
static void print_padded(uint64_t n, int width) {
  int digits = 1;
  for (uint64_t m = n; m >= 10; m /= 10) digits++;
  for (int i = digits; i < width; i++) print(" ");
  print_number(n);
}

#ifdef BENCH_HAS_KV_CACHE
// Prints `scaled` / 10^decimals with that many decimals, right-aligned in
// `width` columns.
static void print_fixed(uint64_t scaled, int decimals, int width) {
  uint64_t unit = 1;
  for (int i = 0; i < decimals; i++) unit *= 10;
  print_padded(scaled / unit, width - decimals - 1);
  print(".");
  for (uint64_t d = unit / 10; d > 0; d /= 10) {
    char digit[2] = {(char) ('0' + scaled / d % 10), '\0'};
    print(digit);
  }
}
#endif

// The reference: the plain loop, one row at a time, in index order. The
// compiler keeps it scalar (it may not reorder float additions), so its time
// is also the scalar baseline.
__attribute__((noinline)) static void reference_product(const tensor_t matrix, const float32* vector, float32* out) {
  uint32 rows = matrix.dims[0], cols = matrix.dims[1];
  for (uint32 i = 0; i < rows; i++) {
    float32 sum = 0;
    for (uint32 j = 0; j < cols; j++) sum += matrix.values[i * cols + j] * vector[j];
    out[i] = sum;
  }
}

// Times matrix_vector_product on `matrix` and compares it with the reference.
// The difference is printed in millionths. A matmul that adds in another
// order (NEON) differs in the last bits, so a small number here is normal;
// a large one is a bug.
static void bench_matmul(const char* name, tensor_t matrix, uint32 reps, float32* out, float32* ref) {
  uint32 rows = matrix.dims[0], cols = matrix.dims[1];

  // a fixed input with values between -1 and 1
  float32* in = (float32*) plat_alloc_bytes(cols * sizeof(float32));
  uint32 state = 12345u;
  for (uint32 j = 0; j < cols; j++) {
    state = state * 1664525u + 1013904223u;
    in[j] = (float32) ((int32) (state >> 8) % 2001 - 1000) / 1000.0f;
  }
  tensor_t vector = {.n_dims = 1, .dims = {cols}, .values = in};

  uint32 ref_reps = reps / 3 > 2 ? reps / 3 : 2;
  uint64_t ref_start = plat_get_time_ns();
  for (uint32 r = 0; r < ref_reps; r++) reference_product(matrix, in, ref);
  uint64_t ref_us = (plat_get_time_ns() - ref_start) / 1000 / ref_reps;

  uint64_t start = plat_get_time_ns();
  for (uint32 r = 0; r < reps; r++) matrix_vector_product(matrix, vector, out);
  uint64_t total_us = (plat_get_time_ns() - start) / 1000;

  float32 max_diff = 0;
  for (uint32 i = 0; i < rows; i++) {
    float32 d = out[i] - ref[i];
    if (d < 0) d = -d;
    if (d > max_diff) max_diff = d;
  }

  print("  ");
  print(name);
  print_padded(rows, 7);
  print(" x");
  print_padded(cols, 4);
  print_padded(total_us / reps, 10);
  print(" us/call");
  // the plain scalar loop on the same input, and how many times faster the
  // engine's version is (in hundredths)
  uint64_t us = total_us / reps;
  print("   scalar loop");
  print_padded(ref_us, 8);
  print(" us  x");
  print_number(us > 0 ? ref_us / us : 0);
  print(".");
  uint64_t frac = us > 0 ? ref_us * 100 / us % 100 : 0;
  if (frac < 10) print("0");
  print_number(frac);
  // millions of multiply-adds in one second
  uint64_t mul_adds = (uint64_t) rows * cols * reps;
  print_padded(total_us > 0 ? mul_adds / total_us : 0, 6);
  print(" M mul-add/s   max diff ");
  print_number((uint64_t) (max_diff * 1000000.0f));
  print(" e-6\n");
}

#ifdef BENCH_HAS_THREADS
static volatile uint32 threads_ran;
static void empty_thread(void* arg) {
  (void) arg;
  threads_ran++;
}

// The cost of one plat_thread_create plus plat_thread_join, with a thread
// function that does nothing: what a threaded matmul pays for each thread.
static void bench_threads(void) {
  const uint32 rounds = 50;
  uint64_t start = plat_get_time_ns();
  for (uint32 r = 0; r < rounds; r++) {
    int tid = plat_thread_create(empty_thread, 0);
    if (tid < 0) {
      print("thread create + join: plat_thread_create failed\n");
      return;
    }
    plat_thread_join(tid);
  }
  uint64_t us = (plat_get_time_ns() - start) / 1000;
  print("thread create + join: ");
  print_number(us / rounds);
  print(" us each (");
  print_number(threads_ran);
  print(" of ");
  print_number(rounds);
  print(" threads ran)\n");
}
#endif

// The text of the forward pass. encode needs room for two more tokens than
// the text has chars, so the text is short; if it gives fewer than 64 tokens,
// the tokens repeat to fill the rest.
#define BENCH_TOKENS 64
static const char bench_text[] =
    "Once upon a time, there was a little girl named Lily. She loved to play outside in the "
    "sunshine. One day, she saw a big, red ball in the sky. It was the sun! She thought it was "
    "so pretty.";
#ifdef BENCH_HAS_KV_CACHE
// The default prompt of `llama` (user/llama/main.c).
static const char run_prompt[] = "Once upon a time, there was a little";
#endif

int main(void) {
  const void* weights;
  uint64_t weights_size = plat_locate_weights(&weights);
  if (weights_size == 0) {
    print("llamabench: could not find the weights (was the system started with model.bin?)\n");
    return 1;
  }
  llama_2_model_t model;
  if (load_llama_2_model(weights, weights_size, &model) != 0) return 2;

  const void* tokenizer_file;
  uint64_t tokenizer_size = plat_locate_tokenizer(&tokenizer_file);
  if (tokenizer_size == 0) return 3;
  tokenizer_t tokenizer;
  model_config_t config = model.model_config.generic_model_config;
  if (load_tokenizer(tokenizer_file, tokenizer_size, config.vocab_size, &tokenizer) != 0) return 4;

  print("llamabench: dim ");
  print_number(config.dim);
  print(", hidden_dim ");
  print_number(config.hidden_dim);
  print(", layers ");
  print_number(config.num_layers);
  print(", vocab ");
  print_number(config.vocab_size);
  print("\n");

  // how this copy of the engine was compiled (see the Makefile)
  print("build: ");
#ifdef MATMUL_SCALAR
  print("scalar matmul");
#else
  print("engine's default matmul");
#endif
#ifdef MATMUL_MULT_ADD_THRESHOLD
  print(", threads for matmuls of at least ");
  print_number((uint64_t) MATMUL_MULT_ADD_THRESHOLD);
  print(" multiply-adds");
#else
  print(", engine's default thread threshold");
#endif
  print("\n");

  // --- 1. matmul ---
  print("matrix_vector_product:\n");
  float32* out = (float32*) plat_alloc_bytes(config.vocab_size * sizeof(float32));
  float32* ref = (float32*) plat_alloc_bytes(config.vocab_size * sizeof(float32));
  bench_matmul("attention query ", view_layer(model.attn_weights.query_weights, 0), 300, out, ref);
  bench_matmul("mlp project up  ", view_layer(model.mlp_weights.project_up_matrix, 0), 120, out, ref);
  bench_matmul("mlp project down", view_layer(model.mlp_weights.project_down_matrix, 0), 120, out, ref);
  bench_matmul("logits          ", model.token_embedding_table, 6, out, ref);

#ifdef BENCH_HAS_THREADS
  bench_threads();
#endif

  // --- 2. full forward pass ---
  run_state_t run_state;
  if (set_up_run_state(MAX_TOTAL_TOKENS, &model, &run_state) < 0) return 5;
  uint32* tokens = (uint32*) run_state.tokens.values;
  int num_tokens = encode(bench_text, (uint32) text_len(bench_text), tokenizer, tokens, MAX_TOTAL_TOKENS);
  if (num_tokens < 8) return 6;
  int encoded_tokens = num_tokens;
  for (; num_tokens < BENCH_TOKENS; num_tokens++) {
    tokens[num_tokens] = tokens[1 + (num_tokens - encoded_tokens) % (encoded_tokens - 1)];  // not BOS
  }

#ifdef BENCH_HAS_KV_CACHE
  // The engine keeps the keys and values of the earlier positions, so a token
  // costs one position. Each line is the mean over a range of positions, and
  // the token the model picks after the last one.
  print("tokens of the text, one position at a time (");
  print_number((uint64_t) encoded_tokens);
  print(" tokens in the text):\n");
  for (uint32 i = 0; i < (uint32) num_tokens; i++) embed(i, &run_state, &model);
  uint32 range_first = 0, range_end = 8;
  uint64_t range_start = plat_get_time_ns();
  for (uint32 idx = 0; idx < (uint32) num_tokens; idx++) {
    tensor_t logits = llama_generate_next_token(idx, &model, &run_state);
    if (idx + 1 != range_end) continue;
    uint64_t us = (plat_get_time_ns() - range_start) / 1000;
    uint32 next = argmax(logits.values, tokenizer.num_entries);

    print("  positions ");
    print_padded(range_first, 2);
    print(" to ");
    print_padded(idx, 2);
    print_padded(us / 1000, 8);
    print(" ms");
    print_fixed(us / (range_end - range_first) / 100, 1, 8);
    print(" ms/token   next token id ");
    print_number(next);
    print("\n");

    range_first = range_end;
    range_end *= 2;
    range_start = plat_get_time_ns();
  }

  // --- 3. the run that `llama` does ---
  // The same steps as llama_infer_from_text, without the text output: the
  // prompt goes through every layer but its last token (prefill), then each
  // new token is one position.
  uint64_t run_start = plat_get_time_ns();
  int prompt_tokens = encode(run_prompt, (uint32) text_len(run_prompt), tokenizer, tokens, MAX_TOTAL_TOKENS);
  if (prompt_tokens < 2) return 7;
  for (uint32 i = 0; i < (uint32) prompt_tokens; i++) embed(i, &run_state, &model);
  for (uint32 block = 0; block < config.num_layers; block++) {
    for (uint32 i = 0; i + 1 < (uint32) prompt_tokens; i++) {
      per_tok_block_forward_pass(i, block, &model, &run_state);
    }
  }
  uint64_t prefill_ns = plat_get_time_ns() - run_start;

  uint64_t first_ns = 0;
  uint32 len = (uint32) prompt_tokens;
  while (len < (uint32) prompt_tokens + MAX_OUTPUT_LEN_TOKENS) {
    tensor_t logits = llama_generate_next_token(len - 1, &model, &run_state);
    uint32 best = argmax(logits.values, tokenizer.num_entries);
    if (first_ns == 0) first_ns = plat_get_time_ns() - run_start;
    if (best == BOS_TOKEN) break;
    tokens[len] = best;
    embed(len, &run_state, &model);
    len++;
  }
  uint64_t run_ns = plat_get_time_ns() - run_start;
  uint32 generated = len - (uint32) prompt_tokens;

  print("generation as in llama (prompt of ");
  print_number((uint64_t) prompt_tokens);
  print(" tokens, no text output in the times):\n");
  print("  prefill of the prompt  ");
  print_padded(prefill_ns / 1000000, 8);
  print(" ms\n");
  print("  first new token after  ");
  print_padded(first_ns / 1000000, 8);
  print(" ms\n  ");
  print_padded(generated, 3);
  print(" new tokens in      ");
  print_padded(run_ns / 1000000, 8);
  print(" ms");
  if (generated > 0 && run_ns > 0) {
    print_fixed(run_ns / generated / 100000, 1, 8);
    print(" ms/token");
    print_fixed((uint64_t) generated * 100 * 1000000000 / run_ns, 2, 8);
    print(" tokens/s");
  }
  print("\ntext: ");
  for (uint32 i = (uint32) prompt_tokens; i < len; i++) decode(&tokens[i], 1, tokenizer);
  print("\n");
#else
  print("forward pass (");
  print_number((uint64_t) encoded_tokens);
  print(" tokens in the text):\n");
  uint64_t first_ms = 0, last_ms = 0;
  uint32 first_len = 0, last_len = 0;
  for (uint32 len = 8; len <= 64 && len <= (uint32) num_tokens; len *= 2) {
    uint64_t start = plat_get_time_ns();
    tensor_t logits = llama_infer_from_tokens(tokens, len, &model, &run_state);
    uint64_t ms = (plat_get_time_ns() - start) / 1000000;
    uint32 next = argmax(logits.values, tokenizer.num_entries);

    print("  ");
    print_padded(len, 3);
    print(" tokens");
    print_padded(ms, 8);
    print(" ms");
    print_padded(ms / len, 6);
    print(" ms/token   next token id ");
    print_number(next);
    print("\n");

    if (first_len == 0) { first_len = len; first_ms = ms; }
    last_len = len; last_ms = ms;
  }

  // Without a KV cache, the pass at n tokens costs about a + b * n. Estimate
  // the run that `llama` does: 100 new tokens after a 10-token prompt.
  if (last_len > first_len && last_ms >= first_ms) {
    uint64_t b_us = (last_ms - first_ms) * 1000 / (last_len - first_len);  // per token
    uint64_t a_us = first_ms * 1000 > b_us * first_len ? first_ms * 1000 - b_us * first_len : 0;
    uint64_t total_us = 0;
    for (uint32 n = 10; n < 110; n++) total_us += a_us + b_us * n;
    print("estimate: 100 new tokens after a 10-token prompt take ");
    print_number(total_us / 1000000);
    print(" s (");
    print_number(a_us / 1000);
    print(" ms + ");
    print_number(b_us / 1000);
    print(" ms per token in the sequence, for each new token)\n");
  }

#endif

  print("LLAMABENCH DONE\n");
  return 0;
}
