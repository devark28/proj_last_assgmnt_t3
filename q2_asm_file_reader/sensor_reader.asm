; sensor_reader.asm
; Reads sensor_readings.txt one buffer at a time and reports how many
; lines it contains in total, and how many of those lines actually hold
; data (as opposed to being blank). Works directly with Linux syscalls,
; no libc, so it links with `ld` alone.

section .data
    filename        db "sensor_readings.txt", 0

    err_open_msg    db "Error: could not open sensor_readings.txt", 10
    err_open_len    equ $ - err_open_msg
    err_read_msg    db "Error: failed while reading sensor_readings.txt", 10
    err_read_len    equ $ - err_read_msg

    total_label     db "Total records: "
    total_label_len equ $ - total_label
    valid_label     db "Valid records: "
    valid_label_len equ $ - valid_label

section .bss
    read_buffer     resb 4096   ; one chunk of the file at a time
    digit_buffer    resb 24     ; scratch space for decimal conversion
    total_lines     resq 1
    valid_lines     resq 1
    fd              resq 1
    line_has_data   resb 1      ; 1 if the current line has a non-CR/LF byte
    line_has_bytes  resb 1      ; 1 if the current line has any byte at all

section .text
    global _start

_start:
    ; --- open the file read-only ---
    mov rax, 2                  ; sys_open
    lea rdi, [filename]
    xor rsi, rsi                ; O_RDONLY
    xor rdx, rdx
    syscall
    test rax, rax
    js .open_failed             ; negative fd means open() failed
    mov [fd], rax

    mov qword [total_lines], 0
    mov qword [valid_lines], 0
    mov byte [line_has_data], 0
    mov byte [line_has_bytes], 0

; --- read the file chunk by chunk until EOF ---
.read_loop:
    mov rax, 0                  ; sys_read
    mov rdi, [fd]
    lea rsi, [read_buffer]
    mov rdx, 4096
    syscall
    test rax, rax
    js .read_failed             ; negative return means a read error
    jz .eof                     ; zero return means end of file

    mov r12, rax                ; r12 = bytes returned in this chunk
    lea r13, [read_buffer]      ; r13 = base of this chunk
    xor r14, r14                ; r14 = byte index within the chunk

; --- walk the chunk one character at a time ---
.byte_loop:
    cmp r14, r12
    jge .read_loop               ; chunk exhausted, read the next one

    movzx eax, byte [r13 + r14]
    cmp al, 10                    ; '\n' always ends a line (LF or CRLF)
    je .end_of_line
    cmp al, 13                    ; '\r' is an ending marker, not data
    je .carriage_return

    ; anything else is a real measurement character
    mov byte [line_has_data], 1
    mov byte [line_has_bytes], 1
    jmp .next_byte

.carriage_return:
    mov byte [line_has_bytes], 1
    jmp .next_byte

.end_of_line:
    inc qword [total_lines]
    cmp byte [line_has_data], 0
    je .line_counted              ; empty line: only total_lines advances
    inc qword [valid_lines]
.line_counted:
    mov byte [line_has_data], 0
    mov byte [line_has_bytes], 0

.next_byte:
    inc r14
    jmp .byte_loop

; --- end of file: count a final, unterminated line if one exists ---
.eof:
    cmp byte [line_has_bytes], 0
    je .close_file
    inc qword [total_lines]
    cmp byte [line_has_data], 0
    je .close_file
    inc qword [valid_lines]

.close_file:
    mov rax, 3                    ; sys_close
    mov rdi, [fd]
    syscall

    lea rdi, [total_label]
    mov rsi, total_label_len
    call print_string
    mov rdi, [total_lines]
    call print_number

    lea rdi, [valid_label]
    mov rsi, valid_label_len
    call print_string
    mov rdi, [valid_lines]
    call print_number

    xor rdi, rdi
    mov rax, 60                   ; sys_exit(0)
    syscall

.open_failed:
    lea rdi, [err_open_msg]
    mov rsi, err_open_len
    call print_string
    mov rdi, 1
    mov rax, 60                   ; sys_exit(1)
    syscall

.read_failed:
    lea rdi, [err_read_msg]
    mov rsi, err_read_len
    call print_string
    mov rdi, 1
    mov rax, 60                   ; sys_exit(1)
    syscall

; print_string(rdi = pointer, rsi = length): write() to stdout
print_string:
    push rax
    push rdi
    push rsi
    push rdx
    mov rdx, rsi
    mov rsi, rdi
    mov rdi, 1
    mov rax, 1
    syscall
    pop rdx
    pop rsi
    pop rdi
    pop rax
    ret

; print_number(rdi = unsigned 64-bit value): prints decimal digits + newline
print_number:
    push rax
    push rbx
    push rcx
    push rdx
    push rdi
    push rsi

    lea rbx, [digit_buffer + 23]  ; fill the buffer backward from the end
    mov byte [rbx], 10            ; trailing newline
    mov rax, rdi
    mov rcx, 10

.divide_loop:
    xor rdx, rdx
    div rcx                       ; rax:rdx = rax / 10, rdx = rax % 10
    add dl, '0'
    dec rbx
    mov [rbx], dl
    test rax, rax
    jnz .divide_loop

    lea rdx, [digit_buffer + 24]
    sub rdx, rbx                  ; rdx = digits + newline byte count
    mov rsi, rbx
    mov rdi, 1
    mov rax, 1
    syscall

    pop rsi
    pop rdi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    ret
