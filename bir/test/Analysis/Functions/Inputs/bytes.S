.text
.globl bytes
bytes:
  movq %rdi, %rax
  movq %rsi, %rcx
  movb %ah, %cl
  movb %ch, %al
  movq %rcx, (%rdx)
  movq %rax, 8(%rdx)
  retq
