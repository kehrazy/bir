function(bir_tablegen ofn)
  tablegen_internal(BIR ${ARGV})
  set(TABLEGEN_OUTPUT ${TABLEGEN_OUTPUT} PARENT_SCOPE)
endfunction()
