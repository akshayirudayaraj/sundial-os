#include "model.h"
#include "syscall.h"
#include "compositor.h"
#include "console.h"
#include "context.h"
#include "debug.h"
#include "file.h"
#include "interrupts.h"
#include "kalloc.h"
#include "limits.h"
#include "memlayout.h"
#include "mm.h"
#include "pipe.h"
#include "proc.h"
#include "ringbuf.h"
#include "scheduling.h"
#include "types.h"
#include "uaccess.h"
#include "utils.h"
#include "init.h"
#include "userprogs.h"

#include "drivers/timer.h"
#include "drivers/uart.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_map.h"
#include "vm/mmu_regs.h"
#include "vm/tlb.h"

typedef int64 (*syscall_ptr_t)(context_t *);

static bool occupied_windows[NUM_WINDOW_CELLS];

void free_window_cell(struct proc* p) {
  if (p->shared_state->window_cell < 0) return;
  occupied_windows[p->shared_state->window_cell] = false;
  p->shared_state->window_cell = -1;
}

static syscall_ptr_t dispatch_table[SYS_open_console + 1] = {
  [SYS_yield] = sys_yield,
  [SYS_ticks] = sys_ticks,
  [SYS_write] = sys_write,
  [SYS_read] = sys_read,
  [SYS_peek] = sys_peek,
  [SYS_getpid] = sys_getpid,
  [SYS_process_info] = sys_process_info,
  [SYS_init_canvas] = sys_init_canvas,
  [SYS_wait_for_vsync] = sys_wait_for_vsync,
  [SYS_spawn] = sys_spawn,
  [SYS_exit] = sys_exit,
  [SYS_wait] = sys_wait,
  [SYS_pipe] = sys_pipe,
  [SYS_close] = sys_close,
  [SYS_sbrk] = sys_sbrk,
  [SYS_thread_create] = sys_thread_create,
  [SYS_thread_exit] = sys_thread_exit,
  [SYS_thread_join] = sys_thread_join,
  [SYS_model_map] = sys_model_map,
  [SYS_open_console] = sys_open_console,
};

[[noreturn]] void handle_syscall(context_t* ctx, uint64 number) {
  cur_proc->saved_ctx = ctx;

  uint64 num_syscalls = sizeof(dispatch_table) / sizeof(dispatch_table[0]);
  if (number >= num_syscalls || dispatch_table[number] == 0) {
    ctx->gp_registers[0] = -1;
    restore_context(ctx);
  } else {
    ctx->gp_registers[0] = dispatch_table[number](ctx);
    restore_context(ctx);
  }
}

int64 sys_yield(context_t* ctx) {
  ctx->gp_registers[0] = 0;
  yield();
}

int64 sys_ticks(context_t* ctx) {
  (void) ctx;
  uint64 count = get_cur_num_ticks();
  uint64 freq = timer_get_freq();
  return count * 1000 / freq;
}

int64 sys_write(context_t* ctx) {
  int fd = (int) ctx->gp_registers[0];
  void* buf = (void*) ctx->gp_registers[1];
  size_t n = (size_t) ctx->gp_registers[2];

  size_t total_bytes_to_send = n;

  file_t* file = get_file_from_fd_number(fd);

  if (file == nullptr || !user_range_ok(buf, n, false)) {
    return -1;
  }

  size_t MAX_WRITE_BYTES_PER = 128;
  char kbuf[MAX_WRITE_BYTES_PER];

  while (n > 0) {
    uint64 to_write = (n > MAX_WRITE_BYTES_PER) ? MAX_WRITE_BYTES_PER : n;

    int success = copy_from_user(kbuf, buf, to_write);
    if (success < 0) return -1;
    else {
      n -= to_write;
      buf += to_write;
    }

    if (file->resource_type == FILE_CONSOLE) {
      for (size_t i = 0; i < to_write; i++) {
        uart_send(*(kbuf + i));
      }
    } else if (file->resource_type == PIPE_WRITE_END) {
      pipe_t* pipe = file->pipe;

      for (size_t i = 0; i < to_write; i++) {
        if (pipe->read_head.ref_count == 0) return -1;

        while (ringbuf_is_full(&pipe->buf)) { 
          if (pipe->read_head.ref_count == 0) return -1;
          block(&pipe->write_channel);
        }

        ringbuf_push(&pipe->buf, *(kbuf + i));
      }

      wakeup(&pipe->read_channel);
    } else {
      return -1;
    }
  }

  return total_bytes_to_send;
}

int64 sys_read(context_t* ctx) {
  int fd = (int) ctx->gp_registers[0];
  void* buf = (void*) ctx->gp_registers[1];
  size_t n = (size_t) ctx->gp_registers[2];

  file_t* file = get_file_from_fd_number(fd);

  if (file == nullptr || !user_range_ok(buf, n, true)) {
    return -1;
  }

  if (n == 0) return 0;

  size_t count;
  ringbuf_t* databuf;

  if (file->resource_type == FILE_CONSOLE) {
    databuf = &cur_proc->shared_state->input_buf;
    while (console_hasc() <= 0) {
      block(databuf);
    }

    count = (size_t) console_hasc();
  } else if (file->resource_type == PIPE_READ_END) {
    databuf = &file->pipe->buf; // should exist

    while (ringbuf_is_empty(databuf) && 
      file->pipe->write_head.ref_count > 0) {
      block(&file->pipe->read_channel);
    }

    count = databuf->count;
  } else { // pipe write end, or something's gone wrong
    return -1;
  }

  uint8 kbuf[RINGBUF_CAPACITY];
  uint64 bytes_to_write = (n > count) ? count : n;

  for (uint64 i = 0; i < bytes_to_write; i++) {
    ringbuf_pop(databuf, kbuf + i);
  }

  int success = copy_to_user(buf, kbuf, bytes_to_write);
  if (success < 0) return -1;

  if (file->resource_type == PIPE_READ_END) {
    wakeup(&file->pipe->write_channel);
  }

  return bytes_to_write;
}

int64 sys_peek(context_t* ctx) {
  int fd = (int) ctx->gp_registers[0];

  file_t* file = get_file_from_fd_number(fd);

  if (file == nullptr) {
    return -1;
  }

  if (file->resource_type == FILE_CONSOLE) {
    return console_hasc();
  } else if (file->resource_type == PIPE_READ_END) {
    if (file->pipe->write_head.ref_count == 0 && ringbuf_is_empty(&file->pipe->buf)) return -1;

    return file->pipe->buf.count;
  } else {
    return -1;
  }
}

int64 sys_getpid(context_t* ctx) {
  (void) ctx;
  return cur_proc->pid;
}

int64 sys_process_info(context_t* ctx) {
  struct proc_info* buf = (struct proc_info*) ctx->gp_registers[0];
  int max = (int) ctx->gp_registers[1];

  if (max < 0 || !user_range_ok(buf, max * sizeof(struct proc_info), true)) {
    return -1;
  }

  int n = 0;
  for (int i = 0; i < N_PROC && n < max; i++) {
    struct proc* p = &proc_table[i];
    if (p->process_state == UNUSED) continue;

    struct proc_info pinfo;
    pinfo.pid = p->pid;
    pinfo.parent_pid = p->shared_state->parent_pid;
    copy_str(pinfo.name, p->shared_state->name, PROC_INFO_NAME_LEN);
    copy_str(pinfo.state, proc_state_name(p->process_state), PROC_INFO_STATE_LEN);

    copy_to_user(&buf[n], &pinfo, sizeof(struct proc_info));
    n++;
  }

  return n;
}

int64 sys_init_canvas(context_t* ctx) {
  (void) ctx;

  if (cur_proc->shared_state->canvas != nullptr) return USER_CANVAS_BASE;

  struct fb_info* fb = fb_get_info();
  if (fb->pixels == nullptr) return 0;

  int cell = -1;
  for (int i = 0; i < NUM_WINDOW_CELLS; i++) {
    if (!occupied_windows[i]) {
      cell = i;
      break;
    }
  }
  if (cell < 0) return 0;

  int user_canvas_map_res = pt_map_va_range_to_pa_range(cur_proc->shared_state->top_level_pt, USER_CANVAS_BASE,
     CANVASES_BASE + cur_proc->pid * CANVAS_SIZE, DESC_DATA_PAGE_ATTR, CANVAS_SIZE);
  if (user_canvas_map_res < 0) {
    return 0;
  };

  tlb_flush_all();

  int cw = fb->width / 2;
  int ch = fb->height / 2;
  int col = cell % 2;
  int row = cell / 2;

  cur_proc->shared_state->window = (struct rect){.x = col*cw + 2, .y = row*ch + 2, .width = cw - 4, .height = ch - 4};
  occupied_windows[cell] = true;
  cur_proc->shared_state->window_cell = cell;
  border_redraws_left = 2;  // draw the new window's border

  memzero((void*) USER_CANVAS_BASE, CANVAS_SIZE);

  // compositor uses canvas_location as pixel region start
  cur_proc->shared_state->canvas = (struct canvas*) (cur_proc->shared_state->canvas_location - sizeof(struct canvas));
  cur_proc->shared_state->canvas->pixels = (uint32*) (USER_CANVAS_BASE + sizeof(struct canvas)); // pixels is for the process
  cur_proc->shared_state->canvas->width = cw - 4;
  cur_proc->shared_state->canvas->height = ch - 4;
  cur_proc->shared_state->canvas->stride = cw - 4;
  cur_proc->shared_state->canvas->changed = 0;

  uintptr_t canvas_length = sizeof(struct canvas) + (uintptr_t) cur_proc->shared_state->canvas->height * cur_proc->shared_state->canvas->stride * sizeof(uint32);
  CHECK(canvas_length <= CANVAS_SIZE);

  return USER_CANVAS_BASE;
}

int64 sys_wait_for_vsync(context_t* ctx) {
  (void) ctx;

  if (cur_proc->shared_state->canvas == nullptr) return 0;

  return wait_for_vsync();
}

// TODO: find a different home for this (utils?)
int copy_str_from_user(char* kdst, const char* usrc, size_t max) {
  for (size_t i = 0; i < max; i++) {
    // check the first byte, then each new page the string reaches
    if (i == 0 || PAGE_ALIGNED((uintptr_t) (usrc + i))) {
      if (!user_range_ok(usrc + i, 1, false)) return -1;
    }

    *(kdst + i) = *(usrc + i);

    if (*(kdst + i) == '\0') return i + 1;
  }

  return -1; // at max without null term
}

int64 sys_spawn(context_t* ctx) {
  const char* name = (char*) ctx->gp_registers[0];
  int stdin_fd = (int) ctx->gp_registers[1];
  int stdout_fd = (int) ctx->gp_registers[2];

  char proc_name[PROC_INFO_NAME_LEN]; // swap out with stuff from userprogs?
  int success = copy_str_from_user(proc_name, name, PROC_INFO_NAME_LEN);
  if (success < 0) return -1;

  struct proginfo* program = find_program(proc_name);
  file_t* fd0 = get_file_from_fd_number(stdin_fd);
  file_t* fd1 = get_file_from_fd_number(stdout_fd);

  if (program == nullptr || fd0 == nullptr || fd1 == nullptr) return -1;

  struct proc* p = create_proc(program, cur_proc->shared_state->main_thread_pid, fd0, fd1);
  if (p == nullptr) return -1;

  return p->pid;
}

int64 sys_exit(context_t* ctx) {
  int status = (int) ctx->gp_registers[0];

  kill_cur_proc(cur_proc->shared_state->parent_pid == -1 ? false : true, status);
  return 0; // never reach
}

int64 sys_wait(context_t* ctx) {
  int pid = (int) ctx->gp_registers[0];

  if (pid < 0 || pid >= N_PROC ||
      proc_table[pid].process_state == UNUSED ||
      proc_table[pid].shared_state->parent_pid != cur_proc->shared_state->main_thread_pid ||
      proc_table[pid].shared_state->main_thread_pid != pid) { // can't wait on worker threads, should use join
    return -1;
  }

  while (proc_table[pid].process_state != ZOMBIE) {
    block(&proc_table[proc_table[pid].shared_state->parent_pid]);
  }

  proc_table[pid].process_state = UNUSED;

  return proc_table[pid].exit_status;
}

int64 sys_pipe(context_t* ctx) {
  int* input_fds = (int*) ctx->gp_registers[0];

  if (!user_range_ok(input_fds, 2 * sizeof(int), true)) return -1;

  int free_pipe_idx = -1;
  for (int i = 0; i < N_PIPES; i++) {
    if (pipe_table[i].read_head.ref_count == 0 &&
          pipe_table[i].write_head.ref_count == 0) {
      free_pipe_idx = i;
    }
  }

  if (free_pipe_idx == -1) return -1; // no free pipes

  int read_end_fd = -1, write_end_fd = -1;
  for (int i = 0; i < MAX_NUMBER_FDS; i++) {
    if (read_end_fd == -1 && cur_proc->shared_state->fd_table[i] == nullptr) {
      read_end_fd = i;
    } else if (write_end_fd == -1 && cur_proc->shared_state->fd_table[i] == nullptr) {
      write_end_fd = i;
    }
  }

  if (read_end_fd == -1 || write_end_fd == -1) return -1; // not enough free fds

  cur_proc->shared_state->fd_table[read_end_fd] = &pipe_table[free_pipe_idx].read_head;
  cur_proc->shared_state->fd_table[read_end_fd]->resource_type = PIPE_READ_END;

  cur_proc->shared_state->fd_table[write_end_fd] = &pipe_table[free_pipe_idx].write_head;
  cur_proc->shared_state->fd_table[write_end_fd]->resource_type = PIPE_WRITE_END;

  cur_proc->shared_state->fd_table[read_end_fd]->ref_count++;
  cur_proc->shared_state->fd_table[write_end_fd]->ref_count++;

  cur_proc->shared_state->fd_table[read_end_fd]->pipe = &pipe_table[free_pipe_idx];
  cur_proc->shared_state->fd_table[write_end_fd]->pipe = &pipe_table[free_pipe_idx];

  ringbuf_init(&pipe_table[free_pipe_idx].buf); // need to clear ringbuf!

  int fd_kbuf[] = {read_end_fd, write_end_fd};
  copy_to_user(input_fds, fd_kbuf, 2 * sizeof(int));

  return 0;
}

int64 sys_close(context_t* ctx) {
  int fd = (int) ctx->gp_registers[0];

  file_t* pipe_file = get_file_from_fd_number(fd);

  if (pipe_file == nullptr) return -1;

  pipe_file->ref_count--;

  if (pipe_file->ref_count == 0) {
    if (pipe_file->resource_type == PIPE_WRITE_END) {
      wakeup(&pipe_file->pipe->read_channel);
    } else if (pipe_file->resource_type == PIPE_READ_END) {
      wakeup(&pipe_file->pipe->write_channel);
    }
  }

  cur_proc->shared_state->fd_table[fd] = nullptr;

  return 0;
}

int64 sys_thread_create(context_t* ctx) {
  void* fn = (void*) ctx->gp_registers[0];
  void* arg = (void*) ctx->gp_registers[1];

  struct proc* p = create_thread_as_proc(fn, arg);
  if (p == nullptr) {
    return -1;
  }
  
  return p->pid;
}

int64 sys_thread_exit(context_t* ctx) {
  (void) ctx;

  if (cur_proc->pid == cur_proc->shared_state->main_thread_pid) {
    kill_cur_proc(cur_proc->shared_state->parent_pid == -1 ? false : true, 0);
  }
  
  virt_addr_t thread_stack_start = PAGE_ALIGN_DOWN(USER_STACK_TOP - (cur_proc->pid + 1) * (USER_STACK_SIZE + PAGE_SIZE) + PAGE_SIZE);
  if (pt_unmap_va_range_from_pa(cur_proc->shared_state->top_level_pt, thread_stack_start, USER_STACK_SIZE) < 0) {
    return -1;
  }

  cur_proc->process_state = ZOMBIE;

  cur_proc->shared_state->ref_count--;
  if (cur_proc->shared_state->ref_count == 0) {
    kill_cur_proc(cur_proc->shared_state->parent_pid == -1 ? false : true, 0); // no return
  }

  cur_proc->exit_status = 0;
  wakeup(&proc_table[cur_proc->shared_state->main_thread_pid]);

  scheduler();

  return 0; // never reach
}

int64 sys_thread_join(context_t* ctx) {
  int tid = (int) ctx->gp_registers[0];
  
  if (tid < 0 || tid >= N_PROC ||
      proc_table[tid].process_state == UNUSED ||
      proc_table[tid].shared_state->main_thread_pid != cur_proc->shared_state->main_thread_pid) { 
    return -1;
  }

  while (proc_table[tid].process_state != ZOMBIE) {
    block(&proc_table[proc_table[tid].shared_state->main_thread_pid]);
  }

  proc_table[tid].process_state = UNUSED;

  return proc_table[tid].exit_status;
}

int64 sys_model_map(context_t* ctx) {
  struct model_info* info = (struct model_info*) ctx->gp_registers[0];

  if (!user_range_ok(info, sizeof(struct model_info), true)) return -1;

  const struct model_header* hdr = (const struct model_header*) KERNEL_PHYS_TO_VIRT(MODEL_PHYS_BASE);
  if (hdr->magic != MODEL_MAGIC || hdr->version != MODEL_VERSION) return -1;
  if (hdr->total_size > MODEL_MAX_SIZE) return -1;

  bool already_mapped = user_range_ok((void*) MODEL_VIRT_BASE, 1, false);
  if (!already_mapped) {
    if (pt_map_va_range_to_pa_range(cur_proc->shared_state->top_level_pt, MODEL_VIRT_BASE,
        MODEL_PHYS_BASE, DESC_RODATA_PAGE_ATTR, hdr->total_size) < 0) {
      return -1;
    }
  }

  info->weights = (const void*) (MODEL_VIRT_BASE + hdr->weights_offset);
  info->weights_size = hdr->weights_size;
  info->tokenizer = (const void*) (MODEL_VIRT_BASE + hdr->tokenizer_offset);
  info->tokenizer_size = hdr->tokenizer_size;

  return 0;
}

int64 sys_sbrk(context_t *ctx) {
  int64 increment = (int) ctx->gp_registers[0];

  if (increment == 0) {
    return cur_proc->shared_state->heap_break;
  }

  virt_addr_t new_break = cur_proc->shared_state->heap_break + increment;

  if (new_break >= USER_CANVAS_BASE || new_break < cur_proc->shared_state->heap_start) {
    return -1;
  }

  virt_addr_t cur_end_page_aligned = PAGE_ALIGN_UP(cur_proc->shared_state->heap_break);
  virt_addr_t new_end_page_aligned = PAGE_ALIGN_UP(new_break);

  int64 range_diff = new_end_page_aligned - cur_end_page_aligned;

  if (range_diff > 0) {
    if (pt_map_va_range_to_fresh_pa_range(cur_proc->shared_state->top_level_pt, cur_end_page_aligned, DESC_DATA_PAGE_ATTR, range_diff) < 0) {
      return -1;
    }
  } else {
    if (pt_unmap_va_range_from_pa(cur_proc->shared_state->top_level_pt, new_end_page_aligned, -range_diff) < 0) {
      return -1;
    }
  }

  virt_addr_t old_break = cur_proc->shared_state->heap_break;
  cur_proc->shared_state->heap_break = new_break;
  return old_break;
}

int64 sys_open_console(context_t* ctx) {
  (void) ctx;

  // the caller's lowest-numbered free descriptor
  int fd = -1;
  for (int i = 0; i < MAX_NUMBER_FDS; i++) {
    if (cur_proc->shared_state->fd_table[i] == nullptr) {
      fd = i;
      break;
    }
  }
  if (fd < 0) return -1;

  cur_proc->shared_state->fd_table[fd] = &uart_console;
  uart_console.ref_count++;
  
  cur_proc->shared_state->reads_keyboard = true;
  if (foreground_pid == -1 || ancestor_has_foreground_pid(cur_proc->pid)) {
    foreground_pid = cur_proc->pid;
  }

  return fd;
}
