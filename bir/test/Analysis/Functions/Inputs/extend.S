.text
.globl extend
extend:
  movq %rdi, %rax
  movq %rsi, %rcx
  movw %cx, %ax
  movq %rax, (%rdx)
  movl %ecx, %eax
  movq %rax, 8(%rdx)
  retq
