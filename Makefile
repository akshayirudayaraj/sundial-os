.PHONY: clean format

HOST_OS = $(shell uname -s)
HOST_ARCH = $(shell uname -m)
TOOL_LDFLAGS :=

ifndef IN_CONTAINER
ifneq ("$(wildcard /etc/image-version)","")
    IN_CONTAINER = 1
else
    IN_CONTAINER = 0
endif
endif

# Try to infer the correct TOOLPREFIX if not set
ifndef TOOLPREFIX
ifeq ($(HOST_OS), Darwin)
# MacOS
TOOLPREFIX = aarch64-elf-
TOOL_LDFLAGS += -Wl,-pie,--no-dynamic-linker
else
# Linux/Windows
ifneq ($(HOST_ARCH), aarch64)
TOOLPREFIX = aarch64-linux-gnu-
else
TOOLPREFIX = ""
endif
endif
endif


GCC = $(TOOLPREFIX)gcc
LD = $(TOOLPREFIX)ld
OBJCOPY = $(TOOLPREFIX)objcopy
STRIP = $(TOOLPREFIX)strip
PYTHON ?= python3

MAKEDIR = $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
QEMU ?= qemu-system-aarch64

CFLAGS = -Wall -Wextra -Werror -g -std=gnu2x
# Tell compiler to avoid automatically linking the C standard library and Linux/MacOS startup files
CFLAGS += -nostdlib -nostartfiles -ffreestanding
# atomic builtins as inline instructions, not calls into libgcc (which is not linked)
CFLAGS += -mno-outline-atomics

# Modify the number of debug prints
DEBUG_LVL ?= 0
ifeq ($(DEBUG_LVL),0)
    CFLAGS += -DDEBUG_LEVEL=0
else ifeq ($(DEBUG_LVL),1)
    CFLAGS += -DDEBUG_LEVEL=1
else ifeq ($(DEBUG_LVL),2)
    CFLAGS += -DDEBUG_LEVEL=2
else
    $(error Invalid DEBUG_LVL value: $(DEBUG_LVL). Must be 0, 1 or 2)
endif

# Virtual memory. With VM_ENABLED = 0, the kernel is linked at the physical
# address where it is loaded (kernel/linker.ld). With VM_ENABLED = 1, it is
# linked at high virtual addresses (kernel/linker-vm.ld), which only work once
# boot.S has turned on the MMU.
VM_ENABLED = 1
ifeq ($(VM_ENABLED),0)
    KLINKERSCRIPT = kernel/linker.ld
else ifeq ($(VM_ENABLED),1)
    KLINKERSCRIPT = kernel/linker-vm.ld
else
    $(error Invalid VM_ENABLED value: $(VM_ENABLED). Must be 0 or 1)
endif


ASMFLAGS = -g

# Build flags for kernel code
# -fno-pie ensures all addresses in the kernel are absolute addresses
# since the kernel code is run directly at boot, rather than via an ELF loader
KCFLAGS = -fno-pie
# Prevent compiler from using floating point and SIMD registers in kernel code
KCFLAGS += -mgeneral-regs-only

# The compiler, flags, and kernel linker script this build uses, recorded in
# $(BUILDSTAMP). Every compile rule depends on that file, and the rule for it
# (below) rewrites it only when these change, so switching flags -- e.g.,
# `make qemu DEBUG_LVL=1` after a plain `make`, or a new value of VM_ENABLED
# -- rebuilds everything, and nothing else does.
BUILDSTAMP := .buildflags
BUILDFLAGS := $(GCC) $(CFLAGS) $(KCFLAGS) $(ASMFLAGS) $(TOOL_LDFLAGS) $(KLINKERSCRIPT)


K = kernel
U = user
ULIB = user/lib

# Find all the source files for user code
USRCS  := $(wildcard $(U)/*.c)
UELFS  := $(USRCS:.c=.elf)
UOBJS  := $(patsubst $(U)/%.elf,$(K)/%_kproc.o,$(UELFS))

ULIBSRCS := $(wildcard $(ULIB)/*.c)
ULIBOBJS := $(ULIBSRCS:.c=.o)
UHDRS    := $(wildcard $(U)/*.h) $(wildcard $(ULIB)/*.h)

# The inference engine: the program `llama`. Its sources are in engine/
# (ENGINE_DIR), a git submodule: the engine in src/ and the Sundial platform
# file platform/sundial.c. Its main() is in user/llama/main.c. It is built
# only when both of those files exist, so the kernel builds without the
# submodule (get it with `git submodule update --init`).
ENGINE_DIR ?= engine
# Threads in the engine's matrix-vector product, for `llama` and `llamabench`.
#   0  never: the build sets the engine's threshold so high that no product
#      reaches it. Faster on Sundial, which runs on one core.
#   1  the engine's default threshold: large products run on threads.
LLAMA_THREADS ?= 0
ifeq ($(LLAMA_THREADS),0)
    LLAMA_THREAD_FLAGS := -DMATMUL_MULT_ADD_THRESHOLD=0xffffffffu
else ifeq ($(LLAMA_THREADS),1)
    LLAMA_THREAD_FLAGS :=
else
    $(error Invalid LLAMA_THREADS value: $(LLAMA_THREADS). Must be 0 or 1)
endif
# Records LLAMA_THREADS as $(BUILDSTAMP) records the other flags, so that a
# new value rebuilds the engine objects of the two programs and nothing else.
LLAMA_STAMP := .llamaflags
# A second program, `llamabench` (user/llama/bench.c), measures its speed.
LLAMA_MAIN := $(U)/llama/main.c
LLAMA_BENCH := $(U)/llama/bench.c
LLAMA_PLAT := $(ENGINE_DIR)/platform/sundial.c
ifneq ($(and $(wildcard $(LLAMA_MAIN)),$(wildcard $(LLAMA_PLAT))),)
  UOBJS += $(K)/llama_kproc.o
endif
ifneq ($(and $(wildcard $(LLAMA_BENCH)),$(wildcard $(LLAMA_PLAT))),)
  UOBJS += $(K)/llamabench_kproc.o
  # The thread part of the benchmark needs the platform's thread calls.
  ifneq ($(shell grep -s -l plat_thread_create $(ENGINE_DIR)/platform/platform.h),)
    LLAMA_BENCH_FLAGS := -DBENCH_HAS_THREADS
  endif
  # An engine with a KV cache runs one token at a time, and the benchmark
  # then measures tokens and a full run in place of whole passes.
  ifneq ($(shell grep -s -l llama_generate_next_token $(ENGINE_DIR)/src/forward.h),)
    LLAMA_BENCH_FLAGS += -DBENCH_HAS_KV_CACHE
  endif
  # More copies of the benchmark, each with the engine compiled in another
  # way, so that one boot can compare them. They exist only when the engine's
  # ops.c lets the build set these macros (#ifndef around its #define).
  #   benchnt: no threads         benchat: every matmul on threads
  #   benchsc: scalar matmul, no threads
  ifneq ($(shell grep -s -l 'ifndef MATMUL_MULT_ADD_THRESHOLD' $(ENGINE_DIR)/src/ops.c),)
    LLAMA_VARIANTS += benchnt benchat
    LLAMA_FLAGS_benchnt := -DMATMUL_MULT_ADD_THRESHOLD=0xffffffffu
    LLAMA_FLAGS_benchat := -DMATMUL_MULT_ADD_THRESHOLD=1
    ifneq ($(shell grep -s -l 'MATMUL_SCALAR' $(ENGINE_DIR)/src/ops.c),)
      LLAMA_VARIANTS += benchsc
      LLAMA_FLAGS_benchsc := -DMATMUL_SCALAR -DMATMUL_MULT_ADD_THRESHOLD=0xffffffffu
    endif
  endif
  UOBJS += $(patsubst %,$(K)/%_kproc.o,$(LLAMA_VARIANTS))
endif

# The names of all the programs above (e.g., user/name.c -> name)
# Used by gen_user_prog_info.py
UPROGS := $(patsubst $(K)/%_kproc.o,%,$(UOBJS))

# Find all the source files for kernel code
KSRCS  := $(wildcard $(K)/*.c $(K)/drivers/*.c $(K)/vm/*.c)
KSRCS  := $(sort $(KSRCS) $(K)/userprogs.c)

KASM   := $(wildcard $(K)/*.S $(K)/vm/*.S)
KOBJS  := $(KASM:%.S=%.o) $(KSRCS:%.c=%.o)

OBJDIR = obj
DEPSDIR = .deps
DEPS := $(shell find $(DEPSDIR) -name '*.d' 2>/dev/null)

all: kernel8.img armstub.bin procs.gdb

clean:
	rm -rf kernel8.img
	rm -rf $(K)/*.elf
	find $(K) -name *.o -delete
	rm -rf $(DEPSDIR)
	rm -f $(UOBJS)
	rm -f $(U)/u_klib.h
	rm -f $(U)/syscalls.S $(U)/syscalls.o
	rm -f $(ULIBOBJS)
	rm -f armstub.bin
	rm -f bootloader/armstub.o bootloader/armstub.elf
	rm -rf $(OBJDIR)
	rm -f procs.gdb
	rm -f $(BUILDSTAMP) $(LLAMA_STAMP)
	rm -f $(K)/userprogs.h $(K)/userprogs.c

format:
	find . -name *.[c,h] | xargs clang-format -i

# Always runs, but only touches $(BUILDSTAMP) when the flags differ from the
# ones it recorded; otherwise its timestamp, and everything built after it,
# stays as it was.
$(BUILDSTAMP): FORCE
	@if [ '$(BUILDFLAGS)' != "$$(cat $@ 2>/dev/null)" ]; then \
	    echo "* build flags changed; rebuilding"; \
	    echo '$(BUILDFLAGS)' > $@; \
	fi

$(LLAMA_STAMP): FORCE
	@if [ 'LLAMA_THREADS=$(LLAMA_THREADS) $(LLAMA_THREAD_FLAGS)' != "$$(cat $@ 2>/dev/null)" ]; then \
	    echo 'LLAMA_THREADS=$(LLAMA_THREADS) $(LLAMA_THREAD_FLAGS)' > $@; \
	fi

.PHONY: FORCE
FORCE:

ifneq ($(DEPS),)
include $(DEPS)
endif

###################
# kernel files
###################

$(K)/%.o: $(K)/%.c $(BUILDSTAMP)
	mkdir -p $(@D) $(DEPSDIR)/$(K)/$(*D)
	$(GCC) $(CFLAGS) $(KCFLAGS) -MMD -MP -MF $(DEPSDIR)/$(K)/$*.d -Ikernel -c $< -o $@

$(K)/%.o: $(K)/%.S $(BUILDSTAMP)
	mkdir -p $(DEPSDIR)/$(K)/$(*D)
	$(GCC) $(ASMFLAGS) -MMD -MP -MF $(DEPSDIR)/$(K)/$*.d -c $< -o $@

# Generate the table of user programs (kernel/userprogs.c, kernel/userprogs.h)
$(K)/userprogs.h: FORCE
	@$(PYTHON) $(U)/gen_user_prog_info.py --header $(K)/userprogs.h --source $(K)/userprogs.c $(UPROGS)
$(K)/userprogs.c: $(K)/userprogs.h ;

# Make sure userprogs.h exists before compiling any kernel objects
$(KOBJS): | $(K)/userprogs.h

kernel8.img: $(KOBJS) $(UOBJS) $(KLINKERSCRIPT)
	$(LD) -T $(KLINKERSCRIPT) -o $(K)/kernel8.elf $(KOBJS) $(UOBJS)
	$(OBJCOPY) $(K)/kernel8.elf -O binary kernel8.img


###################
# bootloader
###################

# Bootloader for the Raspberry Pi 3 that sets up tick counter and other hardware configuration.
# The firmware loads this at address 0x0, and it eventually hands over control to the code in
# boot.S.
armstub.bin: bootloader/armstub.S $(BUILDSTAMP)
	$(GCC) $(ASMFLAGS) -c $< -o bootloader/armstub.o
	# Force linker to put the .text segment at address 0x0
	$(LD) -Ttext=0x0 -o bootloader/armstub.elf bootloader/armstub.o
	$(OBJCOPY) bootloader/armstub.elf -O binary $@


###################
# user programs
###################

# Generate trampoline header file
$(U)/u_klib.h: $(K)/memlayout.h
	$(PYTHON) $(U)/gen_klib_header.py > $@

# Generate the user-side system call stubs: one assembly function per
# #define SYS_... line in kernel/syscall.h, so that the kernel and user
# programs share one definition of each system call number.
$(U)/syscalls.S: $(K)/syscall.h $(U)/gen_syscall_stubs.py
	$(PYTHON) $(U)/gen_syscall_stubs.py > $@

$(U)/syscalls.o: $(U)/syscalls.S $(BUILDSTAMP)
	$(GCC) $(ASMFLAGS) -c $< -o $@

# Compile user library files into .o files
$(ULIB)/%.o: $(ULIB)/%.c $(UHDRS) $(U)/u_klib.h $(BUILDSTAMP)
	mkdir -p $(DEPSDIR)/$(ULIB)
	$(GCC) $(CFLAGS) -I$(U) -I$(ULIB) -MMD -MP -MF $(DEPSDIR)/$(ULIB)/$*.d -c $< -o $@

# Compile user programs into .elf files (ELF executables)
# -e _start: set entry point to '_start' (in user/lib/u_start.c), which calls
#            main() and then exit()
# -I$(U) -I$(ULIB): include user/ and user/lib directories for headers
# -static: disable dynamic linking
# -static-pie: create a position-independent executable
# -Wl passes options to the linker, specifically:
#  -nmagic: avoid page alignment of segments in ELF executables (ARM64 requires 64kB alignment, which wastes a lot of space)
#  -T $(U)/procs.ld: use custom linker script to define memory layout
$(U)/%.elf: $(U)/%.c $(ULIBOBJS) $(U)/syscalls.o $(U)/u_klib.h $(BUILDSTAMP) | $(OBJDIR)
	$(GCC) $(CFLAGS) -e _start -I$(U) -I$(ULIB) -static-pie $(TOOL_LDFLAGS) -Wl,-nmagic,-T,$(U)/procs.ld -o $@ $(filter-out %.h $(BUILDSTAMP),$^)
	@cp $@ $(OBJDIR)/$(notdir $@) # Save a copy for GDB

# The inference engine (see ENGINE_DIR above). Unlike the other programs it
# has several source files and is compiled with optimization:
#   -O2                    the forward pass is far too slow without it
#   -fno-stack-protector   no calls to a stack-check function we do not have
# Do not add -ffast-math: it changes the results of float operations, and the
# output is compared with the reference from the host build.
# The engine sources see only their own headers and platform.h. The platform
# file and main() also see the Sundial user library headers.
LLAMA_OBJDIR  := $(OBJDIR)/llama
LLAMA_CFLAGS  := $(CFLAGS) -O2 -fno-stack-protector -I$(ENGINE_DIR)/src -I$(ENGINE_DIR)/platform
LLAMA_SRCS    := $(wildcard $(ENGINE_DIR)/src/*.c)
LLAMA_HDRS    := $(wildcard $(ENGINE_DIR)/src/*.h $(ENGINE_DIR)/platform/*.h)
LLAMA_OBJS    := $(patsubst $(ENGINE_DIR)/src/%.c,$(LLAMA_OBJDIR)/%.o,$(LLAMA_SRCS))
LLAMA_OBJS    += $(LLAMA_OBJDIR)/sundial.o

# The engine and the two main() files below get LLAMA_THREAD_FLAGS. The
# benchmark variants do not: each sets the threshold itself.
$(LLAMA_OBJDIR)/%.o: $(ENGINE_DIR)/src/%.c $(LLAMA_HDRS) $(BUILDSTAMP) $(LLAMA_STAMP)
	@mkdir -p $(LLAMA_OBJDIR)
	$(GCC) $(LLAMA_CFLAGS) $(LLAMA_THREAD_FLAGS) -c $< -o $@

$(LLAMA_OBJDIR)/sundial.o: $(LLAMA_PLAT) $(LLAMA_HDRS) $(UHDRS) $(BUILDSTAMP)
	@mkdir -p $(LLAMA_OBJDIR)
	$(GCC) $(LLAMA_CFLAGS) -I$(U) -I$(ULIB) -c $< -o $@

# The main() of each program: user/llama/<name>.c -> obj/llama/prog/<name>.o
$(LLAMA_OBJDIR)/prog/%.o: $(U)/llama/%.c $(LLAMA_HDRS) $(UHDRS) $(BUILDSTAMP) $(LLAMA_STAMP)
	@mkdir -p $(LLAMA_OBJDIR)/prog
	$(GCC) $(LLAMA_CFLAGS) $(LLAMA_THREAD_FLAGS) $(LLAMA_BENCH_FLAGS) -I$(U) -I$(ULIB) -c $< -o $@

LLAMA_LINK = $(GCC) $(CFLAGS) -e _start -static-pie $(TOOL_LDFLAGS) -Wl,-nmagic,-T,$(U)/procs.ld -o $@ $(filter-out $(BUILDSTAMP),$^)

$(U)/llama.elf: $(LLAMA_OBJDIR)/prog/main.o $(LLAMA_OBJS) $(ULIBOBJS) $(U)/syscalls.o $(BUILDSTAMP) | $(OBJDIR)
	$(LLAMA_LINK)
	@cp $@ $(OBJDIR)/$(notdir $@) # Save a copy for GDB

$(U)/llamabench.elf: $(LLAMA_OBJDIR)/prog/bench.o $(LLAMA_OBJS) $(ULIBOBJS) $(U)/syscalls.o $(BUILDSTAMP) | $(OBJDIR)
	$(LLAMA_LINK)
	@cp $@ $(OBJDIR)/$(notdir $@) # Save a copy for GDB

# One benchmark variant: the engine and bench.c compiled again with the
# variant's flags, into obj/llama/<name>/.
define LLAMA_VARIANT_RULES
$(LLAMA_OBJDIR)/$(1)/%.o: $(ENGINE_DIR)/src/%.c $(LLAMA_HDRS) $(BUILDSTAMP)
	@mkdir -p $(LLAMA_OBJDIR)/$(1)
	$(GCC) $(LLAMA_CFLAGS) $(LLAMA_FLAGS_$(1)) -c $$< -o $$@

$(LLAMA_OBJDIR)/$(1)/bench.o: $(LLAMA_BENCH) $(LLAMA_HDRS) $(UHDRS) $(BUILDSTAMP)
	@mkdir -p $(LLAMA_OBJDIR)/$(1)
	$(GCC) $(LLAMA_CFLAGS) $(LLAMA_FLAGS_$(1)) $(LLAMA_BENCH_FLAGS) -I$(U) -I$(ULIB) -c $$< -o $$@

$(U)/$(1).elf: $(LLAMA_OBJDIR)/$(1)/bench.o $(patsubst $(ENGINE_DIR)/src/%.c,$(LLAMA_OBJDIR)/$(1)/%.o,$(LLAMA_SRCS)) $(LLAMA_OBJDIR)/sundial.o $(ULIBOBJS) $(U)/syscalls.o $(BUILDSTAMP) | $(OBJDIR)
	$$(LLAMA_LINK)
	@cp $$@ $(OBJDIR)/$$(notdir $$@) # Save a copy for GDB
endef
$(foreach v,$(LLAMA_VARIANTS),$(eval $(call LLAMA_VARIANT_RULES,$(v))))

# Turn ELF executable into an object file, so that we can link it into the kernel executable.
$(K)/%_kproc.o: $(U)/%.elf
	$(STRIP) --strip-unneeded $<
	$(OBJCOPY) -I binary $< -O elf64-littleaarch64 -B aarch64 $@ --rename-section .data=.elf_executables,alloc,load,readonly,data,contents

procs.gdb: kernel8.img $(U)/gen_user_symbols.py
	$(PYTHON) $(U)/gen_user_symbols.py -t $(TOOLPREFIX) -o $@ kernel/kernel8.elf $(OBJDIR) $(UPROGS)

$(OBJDIR):
	mkdir -p $@

###################
# Model image for the inference engine
###################

# Directory with stories15M.bin and tokenizer.bin. The two files are not in
# git: the README says where to get them.
MODEL_DIR ?= $(ENGINE_DIR)/models

model.bin: tools/pack_model.py $(MODEL_DIR)/stories15M.bin $(MODEL_DIR)/tokenizer.bin
	$(PYTHON) tools/pack_model.py $(MODEL_DIR)/stories15M.bin $(MODEL_DIR)/tokenizer.bin $@

###################
# QEMU
###################

include qemu.mk


