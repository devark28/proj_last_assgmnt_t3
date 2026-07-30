# Project overview

Five Linux systems programming exercises: ELF binary analysis and reverse
engineering, x86-64 assembly file processing, a Python C extension, a
POSIX multithreaded producer-consumer system, and a concurrent TCP
client-server application. Each question lives in its own directory with
source code, a detailed README, and captured command output (`outputs/`).
All C code builds with a plain `gcc` command and the assembly with plain
`nasm`/`ld` commands; no build system is used anywhere.

## q1_elf_analysis

`program.c` is a small sensor-classification program (three functions
plus `main`, a global variable, a loop, an if/else chain, one `malloc`,
several libc calls) written specifically to be compiled, stripped, and
then reverse-engineered. It's analyzed with `readelf`/`objdump` (section
purposes, linking, PLT/GOT, hardening flags, and reconstructing every
function's identity and logic from address-only disassembly), `strace`
(categorizing every syscall and explaining why `printf` produces one
`write()` instead of ten, and why `time()` produces none at all), and
`gdb` (breakpoints at the entry point, `main`, and a user function, a
call stack, and inspection of a global, the heap, and a stack local).

```bash
gcc -Wall -O0 -fno-inline -o program program.c
strip program
readelf -h program; objdump -d -M intel program
strace -o strace_full.txt ./program
```

In [q1_elf_analysis/README.md](q1_elf_analysis/README.md) there is a full
address-by-address function reconstruction table, a traced loop and a
traced branch mapped back to source, the syscall categorization, and the
full gdb transcript.

## q2_asm_file_reader

`sensor_reader.asm` is a freestanding x86-64 NASM program (raw syscalls
only, no libc) that reads `sensor_readings.txt` a chunk at a time and
reports how many lines it has in total and how many actually contain
data. Two one-byte flags carried across chunk boundaries make CRLF
detection and a missing trailing newline both fall out of the same
per-byte logic used for plain LF, with no special-case buffering.

```bash
nasm -f elf64 -o sensor_reader.o sensor_reader.asm
ld -o sensor_reader sensor_reader.o
./sensor_reader
```

In [q2_asm_file_reader/README.md](q2_asm_file_reader/README.md) there is
a full explanation of the traversal and counting logic plus five test
cases (LF, CRLF, no trailing newline, empty file, missing file) each with
their expected and actual output.

## q3_sensor_extension

`sensor_analysis.c` is a CPython C extension exposing `average`,
`range_value`, `variance`, `count_above`, and `statistics` over a Python
list or tuple of sensor readings, doing every calculation in C with no
intermediate memory allocation (`PySequence_Fast` avoids copying the
input, and every result is folded into a running C variable in a single
pass, except `variance`, which makes a second pass over the mean for
numerical stability).

```bash
python3 setup.py build_ext --inplace
python3 test_sensor_analysis.py
```

In [q3_sensor_extension/README.md](q3_sensor_extension/README.md) there
is a full explanation of the Python-to-C object conversion, the memory
management argument, the formula and time complexity of each function,
and the numerical accuracy reasoning behind the two-pass variance.

## q4_order_processing

`order_system.c` simulates a kitchen (producer) thread, a delivery
(consumer) thread, and a monitoring thread around a fixed-size (5-order)
shared queue, using one mutex and three condition variables: `not_full`
and `not_empty` for the bounded-buffer handoff, and a third used only so
the monitoring thread's periodic report can be interrupted early at
shutdown instead of always sleeping out its full 5-second interval.

```bash
gcc -Wall -Wextra -o order_system order_system.c -lpthread
./order_system
```

In [q4_order_processing/README.md](q4_order_processing/README.md) there
is a full explanation of the synchronization design and a captured
82-second run showing the queue filling to capacity, holding there while
the slower delivery stage catches up, and draining cleanly to zero at
shutdown.

## q5_equipment_booking

A university lab equipment booking system: `server.c` authenticates each
client (plaintext user ID and password checked against `users.txt`, kept
outside the binary) on its own thread, then lets it view and reserve one
of five equipment items, with a mutex serializing the check-then-reserve
decision so two clients can never win the same item. `client.c` connects,
authenticates, displays the equipment list, requests one item, and closes
with `Session closed. Goodbye, <user_id>`.

```bash
gcc -Wall -Wextra -o server server.c -lpthread
gcc -Wall -Wextra -o client client.c
./server      # one terminal
./client      # another, once per user
```

In [q5_equipment_booking/README.md](q5_equipment_booking/README.md)
there is the full text protocol, the concurrency and disconnect-handling
design, and demonstration logs including five clients launched at the
same instant all racing for the same item, with exactly one winning and
the other four cleanly denied.
