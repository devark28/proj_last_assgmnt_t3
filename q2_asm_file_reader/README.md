# Q2: Assembly-Based Sensor File Analysis

`sensor_reader.asm` is a freestanding x86-64 NASM program (no libc, no CRT - it talks to the kernel directly through `syscall`) that reads `sensor_readings.txt`, counts how many lines it has in total, and how many of those lines actually contain a measurement rather than being blank. It prints:

```
Total records: X
Valid records: Y
```

## Build and run

```bash
nasm -f elf64 -o sensor_reader.o sensor_reader.asm
ld -o sensor_reader sensor_reader.o
./sensor_reader
```

`sensor_readings.txt` in this directory is the sample input read by default. There is no linker script or external assembler dependency beyond `nasm` and `ld`, both part of a standard Linux toolchain.

## Design

### Reading the file without libc

Three raw syscalls do all the I/O, using the x86-64 calling convention (`rax` = syscall number, `rdi`/`rsi`/`rdx` = first three arguments):

- `sys_open` (`rax=2`) with `O_RDONLY` (`rsi=0`) on the filename in `.data`.
- `sys_read` (`rax=0`) into a fixed 4096-byte buffer (`read_buffer` in `.bss`), called repeatedly in `.read_loop` until it returns `0` (EOF).
- `sys_close` (`rax=3`) once the read loop ends.

There's no `malloc`-equivalent and no need for one: the file is never held in memory as a whole. Each `read()` call refills the same 4096-byte buffer, and the byte loop below consumes it before the next chunk is requested - so memory use stays constant regardless of file size.

### Counting lines and detecting empty ones

The core traversal is `.byte_loop`, which walks every byte of the current chunk (`r13` = chunk base, `r14` = index, `r12` = bytes in this chunk) with a single comparison-and-branch per byte:

```asm
movzx eax, byte [r13 + r14]
cmp al, 10          ; '\n' -> end of line
je .end_of_line
cmp al, 13          ; '\r' -> ending marker, not data
je .carriage_return
; anything else -> real data
```

Two 1-byte flags in `.bss`, `line_has_bytes` and `line_has_data`, persist across both loop iterations and chunk boundaries:

- `line_has_bytes` is set by *any* character seen since the last line ended, including `\r`.
- `line_has_data` is set only by characters that are neither `\r` nor `\n` - i.e. actual measurement content.

Every `\n` ends a line: `total_lines` always increments, and `valid_lines` increments only if `line_has_data` was set. Both flags reset to `0` afterward. This is what makes CRLF handling free: a `\r` right before `\n` sets `line_has_bytes` but never `line_has_data`, so a `"\r\n"`-only line is correctly counted as present-but-empty, exactly like a bare `"\n"` would be. Because the two flags live in static storage rather than a local variable, a `\r` and `\n` split across two separate `read()` calls (e.g. `\r` is the last byte of one 4096-byte chunk and `\n` is the first byte of the next) is handled correctly with no extra bookkeeping - each byte is still processed on its own merits, one at a time.

At end of file (`.eof`), if a final line was left unterminated (no trailing `\n`) but still had bytes, it's counted once more using the same two flags - otherwise a file like `"24.5\n25.1\n26.8"` (no newline after the last reading) would silently lose its last line.

### Error handling

`open()`'s return value is checked with `test rax, rax` / `js` (jump if negative - Linux syscalls return a negative `errno` on failure, not a separate error flag) before the file descriptor is used for anything. The same check guards every `read()` call. Both failure paths print a message to stdout via `print_string` and exit with status `1` through `sys_exit` (`rax=60`), rather than falling through into `sys_read`/`sys_close` with a bad or missing file descriptor.

### Printing the result

There's no `printf` here, so `print_number` converts a 64-bit value to decimal by repeated division by 10 (`div rcx` with `rcx=10`), writing digits from the end of a small scratch buffer backward so they come out in the right order without a separate reverse step, then does one `write()` syscall for the whole number plus its trailing newline. `print_string` is a straight three-argument wrapper around `write()` used for both the labels and the error messages.

## Test cases

`sensor_readings.txt` (committed) mixes valid readings with three blank lines:

```
24.5
25.1

26.8

23.9
27.0

25.5
26.1
```

```
$ ./sensor_reader
Total records: 10
Valid records: 7
```

Additional cases exercised during development, captured in `outputs/`:

| Input | Expected | Result file |
|---|---|---|
| CRLF endings, one blank `\r\n` line, 4 lines total | `Total: 4`, `Valid: 3` | `outputs/run_crlf_sample.txt` |
| No trailing newline on the last line (`"24.5\n25.1\n26.8"`) | `Total: 3`, `Valid: 3` | `outputs/run_no_trailing_newline.txt` |
| Empty file | `Total: 0`, `Valid: 0` | `outputs/run_empty_file.txt` |
| File missing entirely | error message on stdout, exit code `1` | `outputs/run_missing_file.txt` |
| Original mixed LF sample (above) | `Total: 10`, `Valid: 7` | `outputs/run_lf_sample.txt` |

All five matched the hand-computed expectation, including the two edge cases the assignment calls out specifically (CRLF vs LF, and error handling on a missing file).
