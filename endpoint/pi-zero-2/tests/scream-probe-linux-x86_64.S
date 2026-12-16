.intel_syntax noprefix
.text
.global _start
_start:
    # socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)
    mov eax, 41
    mov edi, 2
    mov esi, 2
    mov edx, 17
    syscall
    test rax, rax
    js fail
    mov r13, rax

    call monotonic
    mov [rip+start_ns], rax
    mov rax, [rip+now]
    mov [rip+deadline], rax
    mov rax, [rip+now+8]
    mov [rip+deadline+8], rax
    and eax, 65535
    or eax, 1
    mov [rip+packet+13], ax
    lea rsi, [rip+id_text]
    lea rdx, [rip+id_text_end]
    call metric

    xor r12d, r12d
send_loop:
    # clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, NULL)
    mov eax, 230
    mov edi, 1
    mov esi, 1
    lea rdx, [rip+deadline]
    xor r10d, r10d
    syscall
    cmp rax, -4
    je send_loop
    test rax, rax
    jne fail

    call monotonic
    test r12d, r12d
    jz first_send
    mov rdx, rax
    sub rdx, [rip+previous_ns]
    cmp rdx, [rip+max_gap_ns]
    jbe check_catchup
    mov [rip+max_gap_ns], rdx
check_catchup:
    cmp rdx, 250000
    jae first_send
    inc qword ptr [rip+catchup]
first_send:
    mov [rip+previous_ns], rax
    mov [rip+packet+9], r12w

    # sendto(fd, packet, 1157, 0, &destination, 16)
    mov eax, 44
    mov rdi, r13
    lea rsi, [rip+packet]
    mov edx, 1157
    xor r10d, r10d
    lea r8, [rip+destination]
    mov r9d, 16
    syscall
    cmp rax, 1157
    jne fail

    inc r12d
    cmp r12d, 40000
    je report
    add qword ptr [rip+deadline+8], 750000
    cmp qword ptr [rip+deadline+8], 1000000000
    jb send_loop
    sub qword ptr [rip+deadline+8], 1000000000
    inc qword ptr [rip+deadline]
    jmp send_loop

report:
    mov eax, r12d
    lea rsi, [rip+sent_text]
    lea rdx, [rip+sent_text_end]
    call metric
    mov rax, [rip+previous_ns]
    sub rax, [rip+start_ns]
    xor edx, edx
    mov ecx, 1000000
    div rcx
    lea rsi, [rip+elapsed_text]
    lea rdx, [rip+elapsed_text_end]
    call metric
    mov rax, [rip+max_gap_ns]
    xor edx, edx
    mov ecx, 1000
    div rcx
    lea rsi, [rip+gap_text]
    lea rdx, [rip+gap_text_end]
    call metric
    mov rax, [rip+catchup]
    lea rsi, [rip+catchup_text]
    lea rdx, [rip+catchup_text_end]
    call metric
    xor edi, edi
    jmp finish

monotonic:
    mov eax, 228
    mov edi, 1
    lea rsi, [rip+now]
    syscall
    test rax, rax
    jne fail
    imul rax, [rip+now], 1000000000
    add rax, [rip+now+8]
    ret

# rax = unsigned decimal value, rsi = label start, rdx = label end.
metric:
    mov rbx, rax
    sub rdx, rsi
    mov eax, 1
    mov edi, 1
    syscall
    mov rax, rbx
    lea rsi, [rip+digits_end]
    dec rsi
    mov byte ptr [rsi], 10
    mov edi, 10
digit:
    xor edx, edx
    div rdi
    add dl, '0'
    dec rsi
    mov [rsi], dl
    test rax, rax
    jne digit
    lea rdx, [rip+digits_end]
    sub rdx, rsi
    mov eax, 1
    mov edi, 1
    syscall
    ret

fail:
    lea rsi, [rip+error_text]
    lea rdx, [rip+error_text_end]
    sub rdx, rsi
    mov eax, 1
    mov edi, 2
    syscall
    mov edi, 1
finish:
    mov eax, 60
    syscall

id_text: .ascii "Run ID: "
id_text_end:
sent_text: .ascii "Packets sent: "
sent_text_end:
elapsed_text: .ascii "Elapsed ms: "
elapsed_text_end:
gap_text: .ascii "Max send gap us: "
gap_text_end:
catchup_text: .ascii "Intervals below 250 us: "
catchup_text_end:
error_text: .ascii "UDP send or Linux monotonic clock failed.\n"
error_text_end:

# The flat .text image is mapped as separate RX and RW pages when packaged.
.org 4096
.align 8
start_ns: .quad 0
previous_ns: .quad 0
max_gap_ns: .quad 0
catchup: .quad 0
now: .quad 0,0
deadline: .quad 0,0
digits: .space 32
digits_end:
destination: .byte 2,0,15,171,192,168,1,77
             .space 8
packet: .byte 4,32,2,3,0x40
        .word 0x4d4c,0,0,0,0,0,40000,0
        .space 1136