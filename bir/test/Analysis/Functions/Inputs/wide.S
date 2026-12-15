.text
.globl wide
wide:
  movq %rdx, %rcx
  movq %rdi, %rax
  imulq %rsi
  movq %rax, (%rcx)
  movq %rdx, 8(%rcx)
  movq %rdx, %rax
  retq
