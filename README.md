# Sundial OS

Sundial OS is a small operating system for the Raspberry Pi 3 (AArch64).
It has a kernel, a window system, a shell, and a set of user programs.
One of the programs is a transformer inference engine I wrote that writes short stories!

The system also runs in QEMU.

![The Sundial OS desktop](docs/desktop.png)

[Demo video](https://drive.google.com/file/d/1HI4ZUxqYmzfhbjlCVECcf3N04QsvHGDv/view?usp=sharing)

I wrote Sundial OS in [CSCI 1670/2670 (Operating Systems)](https://csci1670.github.io/) at Brown University.
The course staff wrote part of the code (refer to [Credits](#credits)).

## Features

Kernel:

- boot on the Raspberry Pi 3 through an EL3 stub, and in QEMU (`raspi3b`)
- processes, with an ELF loader and a kernel stack for each process (16 process slots)
- a stride scheduler with timer preemption
- virtual memory: a page table for each process, a kernel map at high addresses, and a physical page allocator
- CPU caches on, and reports for page faults
- system calls for processes (`spawn`, `exit`, `wait`), I/O (`read`, `write`, `peek`, `pipe`, `close`), memory (`sbrk`) and time (`ticks`, `yield`)
- threads (`thread_create`, `thread_exit`, `thread_join`) with a guard page below each stack
- floating point and NEON registers that the kernel keeps for each thread
- a PL011 UART driver with receive interrupts
- a framebuffer driver through the GPU mailbox

Window system:

- a canvas for each process, and a compositor that copies the canvases to the screen
- four windows in a grid, with a border that shows the window with the keyboard focus
- Shift+Tab moves the keyboard focus to the next window
- a compositor that copies only the canvases that changed, and shows each frame with a buffer flip
- `wait_for_vsync`, which lets a program draw full frames without tears

User programs:

- `sh`: a shell with pipelines (`a | b`), background programs (`&`), `ps`, `uptime` and `wait`
- `gterm`: a terminal in a window. `vtty`: a terminal on the serial console
- `basic`: a TinyBASIC interpreter in a window (`basic_serial` on the serial console)
- `clock`, `pong`, `gsnake`, `logo`: graphics programs
- `lines`, `count`, `upper`: filters for pipelines
- a user library with `malloc` and `free`, strings, a drawing library and a text console
- tests: `threadtest`, `mallocstress`, `malloctest`, `fptest`, `guardtest`, `modeltest`

Inference engine:

- `llama` runs the `stories15M` model (Llama 2 architecture, 15 million parameters) as a user program
- the engine is in a different repository, which is a git submodule in `engine/`
- the firmware or QEMU puts the model image in memory, and the `model_map` system call maps it read-only into the program
- `llamabench` measures the speed of the engine
- on a Raspberry Pi 3B+, `llama` writes 100 tokens in approximately 14 seconds

## Get the code

The inference engine is a git submodule. Clone the repository with its submodule:

    git clone --recurse-submodules https://github.com/akshayirudayaraj/sundial-os.git

If you cloned without the submodule, get it with this command:

    git submodule update --init

The kernel builds without the submodule. Then the system does not have the `llama` programs.

## Tools

- an AArch64 GCC toolchain: `aarch64-elf-gcc` on macOS, `aarch64-linux-gnu-gcc` on x86 Linux
- `qemu-system-aarch64` with the `raspi3b` machine
- Python 3 and GNU Make

If your toolchain has a different prefix, set `TOOLPREFIX`. Example: `make TOOLPREFIX=aarch64-none-elf-`.

## Model files for running inference engine program

The model files are not in this repository. Get them from the llama2.c project:

    mkdir -p engine/models
    curl -L -o engine/models/stories15M.bin https://huggingface.co/karpathy/tinyllamas/resolve/main/stories15M.bin
    curl -L -o engine/models/tokenizer.bin https://github.com/karpathy/llama2.c/raw/master/tokenizer.bin

Then make the model image:

    make model.bin

If the files are in a different directory, set `MODEL_DIR`. Example: `make model.bin MODEL_DIR=~/models`.

## Build and run in QEMU

    make              # builds kernel8.img and armstub.bin
    make qemu         # serial console in your terminal
    make qemu-fb      # serial console, and a window for the display

To stop QEMU, press Ctrl+A, then X.

If `model.bin` is in the top directory, QEMU puts it in memory at start. Then you can run `llama`.

At start, the system runs a shell on the serial console. Type `help` for the commands.
Type `gterm` to open a terminal window on the display.
Other commands that you can try:

    lines | upper | count
    clock &
    pong &
    llama

Build options:

| Option | Default | Function |
|---|---|---|
| `LLAMA_THREADS` | `0` | `0`: the engine does not use threads. `1`: the engine uses threads for large matrices. The output is the same. |
| `DEBUG_LVL` | `0` | `1` or `2` prints more kernel messages. |
| `ENGINE_DIR` | `engine` | The directory of the inference engine. |

Example: `make qemu LLAMA_THREADS=1`. When you change an option, `make` builds the applicable files again.

Note: with GNU Make 3.81 (the `make` of macOS), `make -j` can stop during a second build. Use `make` without `-j`.

## Run on a Raspberry Pi 3

You need a Raspberry Pi 3B or 3B+, a microSD card, and a USB serial adapter (3.3 V).

1. Format the microSD card as FAT32.
2. Copy `bootcode.bin`, `start.elf` and `fixup.dat` from the [Raspberry Pi firmware](https://github.com/raspberrypi/firmware/tree/master/boot) to the card.
3. Do a build with `make`. If you use `llama`, also run `make model.bin`.
4. Copy `kernel8.img` and `armstub.bin` to the card.
5. Copy `docs/config.txt` to the card.
6. If you use `llama`, copy `model.bin` to the card. If not, remove the `initramfs` line from `config.txt`.
7. Connect the serial adapter: GND to pin 6, adapter RX to GPIO 14 (pin 8), adapter TX to GPIO 15 (pin 10).
8. Open the serial port at 115200 baud, 8N1.
9. Connect a display to the HDMI port, then connect the power.

## Code structure

    bootloader/       the EL3 stub that the firmware starts
    kernel/           the kernel
    kernel/drivers/   UART, timer, GPIO, mailbox, framebuffer
    kernel/vm/        page tables, MMU setup, TLB and cache functions, page faults
    user/             the user programs
    user/lib/         the user library
    user/llama/       main() of llama and llamabench
    engine/           the inference engine (git submodule)
    tools/            the script that makes model.bin
    docs/             the screenshot, config.txt for the Pi, and memory layout diagrams

## Credits

The course staff of [CSCI 1670/2670](https://csci1670.github.io/) at Brown University wrote the code that the projects started from.
These files are fully or almost fully theirs:

- the build system: `Makefile` (I added the engine and model rules), `qemu.mk`, and the Python scripts in `user/`
- boot and link files: `bootloader/armstub.S` (adapted from the Raspberry Pi `armstub8.S`), `kernel/linker.ld`, `kernel/linker-vm.ld`, `user/procs.ld`, `kernel/mm.S`
- kernel headers and constants: `kernel/aarch64.h`, `debug.h`, `types.h`, `memlayout.h`, `utils.h`, `drivers/mbox.h`, `drivers/mbox.c`, `drivers/gpio.h`
- virtual memory support: `kernel/vm/mmu_boot.S`, `mmu_enable.c`, `mmu_init.h`, `mmu_regs.h`, `mmu_macros.h`, `mmu_switch.S`, `mmu_test_synth.c`, `tlb.S`, and their headers
- user side: `user/u_types.h`, `lib/u_start.c`, `lib/u_sterm.c`, `hello.c`, `counter.c`, `primecheck.c`, `squares.c`, `pi.c`
- programs that the course supplied: `user/basic.c`, `basic_serial.c`, `clock.c`, `pong.c`, `gsnake.c`, `vtty.c`, `lines.c`, `count.c`, `upper.c`. I connected them to my kernel.

The course also supplied first versions of other files. I completed them or wrote them again.

Other sources:

- `bootloader/armstub.S`: Raspberry Pi (Trading) Ltd. and Stephen Warren, BSD 3-Clause
- `user/font8x8.h`: Daniel Hepper, public domain
- `user/basic.c`: TinyBASIC by Mike Field, from the Tiny BASIC for the 68000 by Gordon Brandly
- [llama2.c](https://github.com/karpathy/llama2.c) by Andrej Karpathy: the model files and the weight format

## License

My code has the MIT license. Refer to [LICENSE](LICENSE).
The files in [Credits](#credits) keep their own notices.
