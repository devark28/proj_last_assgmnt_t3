# Q1: Investigating an ELF Executable

`program.c` is a small sensor-classification tool: it fills a heap-allocated array of readings, averages them, then walks the array again labeling each reading as normal, above-average, or an alert. It exists purely as a vehicle for the analysis below, so the logic is deliberately simple and the three required functions map to three visibly distinct pieces of assembly (a random-fill loop, a summation loop, and a comparison-and-branch loop).

## Program design

| Requirement | Where |
|---|---|
| Three user-defined functions + `main` | `generate_readings`, `compute_average`, `classify_readings` |
| Global variable | `int alert_count` |
| Loop | `for` loop in all three functions |
| Decision statement | `if / else if / else` in `classify_readings` |
| Dynamic memory | `malloc(READING_COUNT * sizeof(double))` in `main` |
| Standard library call | `rand`, `srand`, `time`, `printf`, `free` |
| Meaningful output | per-reading classification + summary line |

## Build and strip

```bash
gcc -Wall -O0 -fno-inline -o program program.c
strip program
```

A second copy, `program_debug`, is kept unstripped and built with `-g` (`gcc -Wall -O0 -fno-inline -g -o program_debug program.c`) purely so GDB has symbols and line numbers to break on in Part D. Only `program.c` and the stripped `program` are the actual deliverable; `program_debug` is a debugging aid, and its existence is itself relevant to Part B's point about stripping - everything gdb can resolve by name here (`main`, `classify_readings`, `alert_count`, ...) becomes address-only work once `strip` removes `.symtab`, which is exactly what Part B is testing.

Raw command output for everything below is saved under `outputs/`.

## Part B: Static analysis

### Architecture and entry point

```
readelf -h program
```

`outputs/readelf_header.txt` shows `Class: ELF64`, `Machine: Advanced Micro Devices X86-64`, `Type: DYN (Position-Independent Executable file)`, `Entry point address: 0x1120`.

The binary is a PIE, so `0x1120` is a file offset, not a runtime address - the loader adds a random base to it. That's confirmed by `ldd program`, which resolves `linux-vdso.so.1`, `libc.so.6`, and `/lib64/ld-linux-x86-64.so.2`: the executable is **dynamically linked**.

### Section purposes

From `outputs/readelf_sections.txt`:

| Section | Purpose in this binary |
|---|---|
| `.text` | All compiled machine code - `_start`, the CRT helpers, and the four functions from `program.c` |
| `.data` | Initialized writable globals. Empty here of real content beyond linker bookkeeping, because `alert_count = 0` is a zero-initializer |
| `.bss` | Zero-initialized writable globals, reserved but not stored in the file. `alert_count` lives here at `0x402c`, inside the `.bss` VMA range `0x4020`–`0x4030` |
| `.plt` / `.plt.sec` | Trampolines used to call functions imported from `libc.so.6` (`printf`, `malloc`, `free`, `rand`, `srand`, `time`, `fwrite`) at runtime |
| `.got` | The addresses those trampolines jump through, filled in by the dynamic linker at load time (here at load time up front, not lazily - see BIND_NOW below) |

### Function reconstruction

`.symtab` is gone after `strip`, but `.dynsym` survives (it's needed for dynamic linking), so every call to a libc function still carries its name in the disassembly. Local functions and `main` have no name in the stripped binary - the mapping below was recovered structurally, then cross-checked against `program_debug`'s `nm` output, which confirmed every address:

| Address | Identity | How it was identified |
|---|---|---|
| `0x1120` | `_start` | Matches the ELF entry point exactly |
| `0x1150`–`0x11b8` | `deregister_tm_clones` / `register_tm_clones` | Standard glibc CRT stubs, present in every dynamically linked non-static binary |
| `0x11c0` | `__do_global_dtors_aux` | Guards a byte flag at `0x4028`, calls `__cxa_finalize@plt` |
| `0x1200` | `frame_dummy` | A single `jmp` into `register_tm_clones` |
| `0x1209` | `generate_readings` | Takes `(rdi, esi)`, loops, calls `rand@plt`, stores a `double` per iteration - matches a two-argument function that writes an array |
| `0x1298` | `compute_average` | Takes `(rdi, esi)`, loops summing into `xmm0`, ends with a single `divsd` - matches sum-then-divide |
| `0x12ff` | `classify_readings` | Takes `(rdi, esi, xmm0)`, loops, and touches the `.bss` address `0x402c` - the only function that writes to a global, matching `alert_count` |
| `0x1439` | `main` | Called from `_start` via `lea rdi, [rip+...] ; call [rip+...]` where the `lea` target is `0x1439` - this is `__libc_start_main` receiving `main`'s address as an argument |

`0x1439` is passed to `_start`'s call target using a GOT-indirected call (`call QWORD PTR [rip+0x2e93]`), because `__libc_start_main` itself lives in `libc.so.6` and is resolved through the `.got`/PLT machinery, same as the other imports.

### One loop, traced

`generate_readings`'s loop (`0x1223`–`0x1292`):

```asm
1223: jmp    128c              ; jump to the condition check first
1225: call   1110 <rand@plt>   ; body: fill readings[i]
...
1288: add    DWORD PTR [rbp-0x4],0x1   ; i++
128c: mov    eax,DWORD PTR [rbp-0x4]   ; load i
128f: cmp    eax,DWORD PTR [rbp-0x1c]  ; compare to count
1292: jl     1225               ; loop while i < count
```

This is the textbook `-O0` shape of a C `for` loop: the compiler places an unconditional jump to the condition check before the first iteration, so the loop test always runs at the bottom, structurally a `do { ... } while` with a pre-check `jmp` - this guarantees `readings[i]` is never written when `count <= 0`.

### One branch, traced

`classify_readings`'s three-way decision starts at `0x1337`:

```asm
1337: movsd  xmm0, [rax]              ; xmm0 = readings[i]
133b: comisd xmm0, [rip+0xd9d]        ; compare against 70.0 (ALERT_THRESHOLD)
1343: jbe    139a                     ; if readings[i] <= 70.0, skip the alert branch
...                                   ; (fall-through: ALERT branch, increments 0x402c)
139a: comisd xmm0, [rbp-0x28]         ; compare against average (stack local)
13b7: jbe    13f0                     ; if readings[i] <= average, go to "normal"
...                                   ; (fall-through: "above average" branch)
13f0: ...                             ; "normal" branch
```

This is `if (readings[i] > ALERT_THRESHOLD) { ... } else if (readings[i] > average) { ... } else { ... }` - each `if` in the source compiles to a `comisd` (floating-point compare) followed by a `jbe` that jumps *past* the branch body when the condition is false, exactly reversing the source-level `>` into a fall-through vs. jump-away structure.

### Linking, PLT/GOT, and hardening

`outputs/readelf_dynamic.txt` shows `FLAGS: BIND_NOW` and `FLAGS_1: NOW PIE`. Combined with the `GNU_RELRO` program header (`outputs/readelf_segments.txt`), this means the binary uses **full RELRO**: the dynamic linker resolves every PLT entry at startup (not lazily on first call) and then the loader remaps `.got` read-only, so a runtime GOT overwrite exploit isn't possible. `GNU_STACK` has no `E` (execute) flag, so the stack is **non-executable (NX)**. `Type: DYN` plus the `PIE` flag in `FLAGS_1` means the whole executable, not just its libraries, is loaded at a randomized base each run - that's why gdb showed `0x0000555555555120` (`_start`) rather than the file's `0x1120`.

## Part C: Dynamic analysis

```bash
strace -o outputs/strace_full.txt ./program
```

The captured `outputs/strace_full.txt` has 32 syscalls. Categorized:

| Category | Syscalls |
|---|---|
| Program start-up (dynamic linking) | `execve`, `access("/etc/ld.so.preload")`, `openat`+`fstat`+`mmap`+`close` for `ld.so.cache`, `openat`+`read`+`pread64`+`fstat`+`mmap`(×4)+`close` for `libc.so.6`, `arch_prctl`, `set_tid_address`, `set_robust_list`, `rseq`, `mprotect`(×3), `prlimit64`, `munmap` |
| Memory management | `brk(NULL)` (query current break), `mmap(..., MAP_ANONYMOUS)` (thread-control-block/anonymous mappings made by the loader), `brk(0x...)` (heap extension - this is where the `malloc` call from `program.c` lands) |
| Input/output | `fstat(1, ...)` (stdout mode check, part of stdio buffering setup), `write(1, "Sensor batch average...", 305)` |
| Program termination | `exit_group(0)` |

Two things worth calling out explicitly:

- **`malloc()` → `brk`.** The source calls `malloc` once, for a 64-byte block (8 doubles). glibc's allocator doesn't syscall on every `malloc`; it only grows the heap with `brk` when its existing arena can't satisfy a request. Here the very first `malloc` call triggers exactly one `brk(0x...)` to carve out a fresh heap arena, and it's the *only* `brk` that isn't `brk(NULL)` (a no-op break query). No further `brk`/`mmap` for allocation shows up because the 64-byte request is served from that single arena for the rest of the run.
- **`printf()` → one `write`, not several.** The source calls `printf` ten times (one average line, eight classification lines, one totals line), but the trace shows a *single* `write(1, ...)` at the very end carrying all 305 bytes. That's stdio buffering: because stdout here is **not a terminal** (it's redirected into `strace`'s captured stream / a file), glibc's C library switches from line-buffered to fully-buffered mode, so every `printf` call appends to an in-process buffer and only `exit_group`'s implicit flush (via the registered `atexit`/`__cxa_finalize` handlers already visible at `0x11e2`/`0x11e7`) issues the real `write` syscall. Running the same binary directly in an interactive terminal produces one `write` per line instead.
- `time(NULL)` never appears as a syscall even though `program.c` calls it. Glibc resolves `time()` through the **vDSO** (`linux-vdso.so.1`, visible in the `ldd` output) - a page of code mapped into every process that lets a handful of read-only kernel-clock lookups happen without a mode switch. `rand`/`srand` never syscall either; they're pure userspace (an internal PRNG state seeded by the `srand` argument).

## Part D: Debugging and memory inspection

`program_debug` (unstripped, `-g`) is used here since GDB needs a symbol table to `break main` by name; the stripped `program` would need address-only breakpoints instead, which is exactly the cost of stripping described in Part B.

```bash
gdb -q ./program_debug
(gdb) break _start
(gdb) break main
(gdb) break classify_readings
(gdb) run
```

Full transcript: `outputs/gdb_session.txt`. Highlights:

- **Entry point breakpoint fires twice.** `break _start` resolves to *two* locations: `/lib64/ld-linux-x86-64.so.2`'s own `_start`, and the executable's `_start` at `0x...120` (PIE-randomized `0x1120`). The interpreter's `_start` is hit first - proof that on a dynamically linked binary, the kernel actually starts executing the **loader**, not the program; the loader resolves the program's imports and only then jumps to the program's own entry point. This is the PLT/GOT machinery from Part B happening before `main` ever runs.
- **Call stack.** At the `classify_readings` breakpoint, `backtrace` shows:
  ```
  #0  classify_readings (readings=0x5555555592a0, count=8, average=74.7...) at program.c:25
  #1  0x... in main () at program.c:50
  ```
  confirming the call chain `main → classify_readings` with the exact arguments passed.
- **Global variable.** `print alert_count` at the `main` breakpoint returns `0` - its `.bss` zero-initialization, inspected before any code has touched it.
- **Dynamically allocated memory.** `print *readings@8` at the `classify_readings` breakpoint prints all 8 doubles from the `malloc`'d heap block by dereferencing the pointer as an 8-element array.
- **Stack-resident local.** `print count` and `print average` at the same breakpoint read `classify_readings`'s own parameters, which at `-O0` are spilled to its stack frame (`[rbp-0x1c]`/`[rbp-0x28]` in the disassembly above) rather than kept in registers.

### Stack, heap, and globals in this program

- **Stack**: holds each function's saved `rbp`, its `int`/`double` parameters and loop counters (e.g. `classify_readings`'s `i`, `count`, `average`). Freed automatically on `ret`; scoped to one call.
- **Heap**: exactly one block, the `READING_COUNT * sizeof(double)` array from `malloc`, alive from the `malloc` call in `main` until the explicit `free` right before `main` returns. Its lifetime is manual and spans multiple function calls (`generate_readings`, `compute_average`, `classify_readings` all receive the same pointer).
- **Global/`.bss`**: `alert_count`, at a fixed address for the whole process lifetime, visible to and mutated by `classify_readings` without being passed as a parameter - the only piece of state in this program that isn't scoped to a single call.

## Reproducing the analysis

```bash
gcc -Wall -O0 -fno-inline -o program program.c
strip program
readelf -h program; readelf -S program; readelf -d program; readelf -l program
objdump -d -M intel program
strace -o strace_full.txt ./program
gcc -Wall -O0 -fno-inline -g -o program_debug program.c
gdb -q ./program_debug   # then: break _start / main / classify_readings, run, backtrace, print ...
```

All captured output referenced above lives in `outputs/`.
