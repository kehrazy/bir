.text
.globl stamp
stamp:
  movq %rdi, %rax
  subq %rsi, %rsi
  jne .Lerror
  movq %rsi, 8(%rdx)
  xorq %rdx, %rax
  movq %rax, (%rdx)
  retq
.Lerror:
  movq $-1, %rax
  retq
