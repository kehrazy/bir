// RUN: not bir-tblgen -gen-op-decls -DOPERANDS %s 2>&1 | FileCheck %s --check-prefix=OPERANDS
// RUN: not bir-tblgen -gen-op-decls -DONE_OPERANDS %s 2>&1 | FileCheck %s --check-prefix=ONE_OPERANDS
// RUN: not bir-tblgen -gen-op-decls -DBOTH_OPERANDS %s 2>&1 | FileCheck %s --check-prefix=BOTH_OPERANDS
// RUN: not bir-tblgen -gen-op-decls -DRESULTS %s 2>&1 | FileCheck %s --check-prefix=RESULTS
// RUN: not bir-tblgen -gen-op-decls -DONE_RESULTS %s 2>&1 | FileCheck %s --check-prefix=ONE_RESULTS
// RUN: not bir-tblgen -gen-op-decls -DBOTH_RESULTS %s 2>&1 | FileCheck %s --check-prefix=BOTH_RESULTS
// RUN: not bir-tblgen -gen-op-decls -DSUCCESSORS %s 2>&1 | FileCheck %s --check-prefix=SUCCESSORS
// RUN: not bir-tblgen -gen-op-decls -DREGIONS %s 2>&1 | FileCheck %s --check-prefix=REGIONS
// RUN: not bir-tblgen -gen-op-decls -DFORMAT %s 2>&1 | FileCheck %s --check-prefix=FORMAT
// RUN: not bir-tblgen -gen-op-decls -DBUILDER %s 2>&1 | FileCheck %s --check-prefix=BUILDER

include "bir/IR/OpBase.td"

#ifdef OPERANDS
// OPERANDS: error: op has multiple variadic operands but no specification over their sizes
def Test_Invalid : BIR_Op<"invalid"> {
  let arguments = (ins Variadic<AnyValue>:$xs, Variadic<AnyValue>:$ys);
}
#endif

#ifdef ONE_OPERANDS
// ONE_OPERANDS: error: op must have at least two variadic operands to use 'AttrSizedOperandSegments' trait
def Test_Invalid : BIR_Op<"invalid", [AttrSizedOperandSegments]> {
  let arguments = (ins Variadic<AnyValue>:$xs);
}
#endif

#ifdef BOTH_OPERANDS
// BOTH_OPERANDS: error: op cannot have both 'AttrSizedOperandSegments' and 'SameVariadicOperandSize' traits
def Test_Invalid : BIR_Op<"invalid", [AttrSizedOperandSegments, SameVariadicOperandSize]> {
  let arguments = (ins Variadic<AnyValue>:$xs, Variadic<AnyValue>:$ys);
}
#endif

#ifdef RESULTS
// RESULTS: error: op has multiple variadic results but no specification over their sizes
def Test_Invalid : BIR_Op<"invalid"> {
  let results = (outs Variadic<AnyValue>:$xs, Variadic<AnyValue>:$ys);
}
#endif

#ifdef ONE_RESULTS
// ONE_RESULTS: error: op must have at least two variadic results to use 'AttrSizedResultSegments' trait
def Test_Invalid : BIR_Op<"invalid", [AttrSizedResultSegments]> {
  let results = (outs Variadic<AnyValue>:$xs);
}
#endif

#ifdef BOTH_RESULTS
// BOTH_RESULTS: error: op cannot have both 'AttrSizedResultSegments' and 'SameVariadicResultSize' traits
def Test_Invalid : BIR_Op<"invalid", [AttrSizedResultSegments, SameVariadicResultSize]> {
  let results = (outs Variadic<AnyValue>:$xs, Variadic<AnyValue>:$ys);
}
#endif

#ifdef SUCCESSORS
// SUCCESSORS: error: only the last successor can be variadic
def Test_Invalid : BIR_Op<"invalid"> {
  let successors = (successor VariadicSuccessor<AnySuccessor>:$targets,
                              AnySuccessor:$last);
}
#endif

#ifdef REGIONS
// REGIONS: error: only the last region can be variadic
def Test_Invalid : BIR_Op<"invalid"> {
  let regions = (region VariadicRegion<AnyRegion>:$bodies, AnyRegion:$last);
}
#endif

#ifdef FORMAT
// FORMAT: error: cannot specify both 'assemblyFormat' and 'hasCustomAssemblyFormat'
def Test_Invalid : BIR_Op<"invalid"> {
  let assemblyFormat = "attr-dict";
  let hasCustomAssemblyFormat = 1;
}
#endif

#ifdef BUILDER
// BUILDER: error: duplicate builder signature
def Test_Invalid : BIR_Op<"invalid"> {
  let builders = [OpBuilder<(ins "int":$x)>, OpBuilder<(ins "int":$y)>];
}
#endif
