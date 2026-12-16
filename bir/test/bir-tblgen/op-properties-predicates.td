// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/IR/OpBase.td"

def NonNegativeI64Prop : ConfinedProp<I64Prop,
  CPred<"$_self >= 0">, "non-negative int64_t">;

class NonEmptyArray<Property p> : ConfinedProp
    <ArrayProp<p>, Neg<CPred<"$_self.empty()">>,
    "non-empty array of " # p.summary>;

def OpWithPredicates : BIR_Op<"op_with_predicates"> {
  let arguments = (ins
    NonNegativeI64Prop:$scalar,
    OptionalProp<NonNegativeI64Prop>:$optional,
    DefaultValuedProp<NonNegativeI64Prop, "0">:$defaulted,
    ConfinedProp<NonNegativeI64Prop,
      CPred<"$_self <= 5">, "between 0 and 5">:$moreConstrained,
    ArrayProp<NonNegativeI64Prop>:$array,
    NonEmptyArray<I64Prop>:$non_empty_unconstrained,
    NonEmptyArray<NonNegativeI64Prop>:$non_empty_constrained,
    // Test applying predicates when the fromStorage() on the optional<> isn't trivial.
    OptionalProp<NonEmptyArray<NonNegativeI64Prop>>:$non_empty_optional,
    I64Prop:$unconstrained
  );
}

// CHECK-LABEL: ::llvm::LogicalResult OpWithPredicates::verifyInvariantsImpl()
// CHECK: getScalar() >= 0
// CHECK: getOptional().has_value()
// CHECK-SAME: (*(getOptional())) >= 0
// CHECK: getDefaulted() >= 0
// CHECK: getMoreConstrained() >= 0
// CHECK-SAME: getMoreConstrained() <= 5
// CHECK: ::llvm::all_of(getArray(),
// CHECK: getNonEmptyUnconstrained().empty()
// CHECK: ::llvm::all_of(getNonEmptyConstrained(),
// CHECK-SAME: getNonEmptyConstrained().empty()
// CHECK: getNonEmptyOptional().has_value()
// CHECK-NOT: getUnconstrained
// CHECK: return ::llvm::success()
