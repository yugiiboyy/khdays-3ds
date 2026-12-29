@ void kh_context_swap(u32 *save_sp, u32 load_sp): sichert die vom Aufgerufenen zu erhaltenden Register und wechselt den Stapel.
    .arm
    .text
    .global kh_context_swap
    .type kh_context_swap, %function
kh_context_swap:
    push {r4-r11, lr}
    vpush {d8-d15}
    vmrs r2, fpscr
    push {r2, r3, r4}          @ 12 Byte; der Rahmen ist 9*4 + 64 + 12 = 112, also durch 8 teilbar
    str sp, [r0]
    mov sp, r1
    pop {r2, r3, r4}
    vmsr fpscr, r2
    vpop {d8-d15}
    pop {r4-r11, pc}

    .global kh_context_first
    .type kh_context_first, %function
kh_context_first:              @ r4 = Funktion, r5 = Argument
    mov r0, r5
    blx r4
    udf #0
