// RUN: bir-tblgen -gen-op-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-op-defs %s | FileCheck %s

include "bir/Interfaces/SideEffectInterfaces.td"

def TEST_Dialect : Dialect {
  let name = "test";
  let cppNamespace = "::bir::test";
}
class TEST_Op<string mnemonic, list<Trait> traits = []> :
    Op<TEST_Dialect, mnemonic, traits>;

def CustomResource : Resource<"CustomResource">;
def ParameterizedResource : Resource<"CustomResource",
    [{::bir::StringAttr::get(getContext(), "parameter")}]>;

// DECL: #include "bir/Interfaces/SideEffectInterfaces.h"
// DECL-LABEL: class SideEffectOpA : public
// DECL-SAME: ::bir::MemoryEffectOpInterface::Trait
// CHECK-LABEL: void SideEffectOpA::getEffects
// CHECK: effects.emplace_back(::bir::MemoryEffects::Write::get(), &getInstruction()->getOpOperand(0), 1, true, ::bir::SideEffects::DefaultResource::get());
// CHECK: for (unsigned idx = 1; idx < getInstruction()->getNumOperands(); ++idx)
// CHECK-NEXT: effects.emplace_back(::bir::MemoryEffects::Read::get(), &getInstruction()->getOpOperand(idx), 0, false, ::bir::SideEffects::DefaultResource::get());
// CHECK: effects.emplace_back(::bir::MemoryEffects::Allocate::get(), ::bir::Value(getInstruction()->getResult(0)), 0, false, CustomResource::get());
def SideEffectOpA : TEST_Op<"side_effect_op_a"> {
  let arguments = (ins
    Arg<AnyValue, "", [MemWriteAt<1, FullEffect>]>,
    Arg<Variadic<AnyValue>, "", [MemRead]>
  );
  let results = (outs Res<AnyValue, "", [MemAlloc<CustomResource>]>);
}

// CHECK-LABEL: void SideEffectOpB::getEffects
// CHECK: effects.emplace_back(::bir::MemoryEffects::Write::get(), 0, false, CustomResource::get());
def SideEffectOpB : TEST_Op<"side_effect_op_b",
    [MemoryEffects<[MemWrite<CustomResource>]>]>;

// CHECK-LABEL: void SideEffectOpC::getEffects
// CHECK: "parameter"), 0, false, CustomResource::get());
def SideEffectOpC : TEST_Op<"side_effect_op_c"> {
  let arguments = (ins Arg<AnyValue, "", [MemRead<ParameterizedResource>]>);
}

// CHECK-LABEL: void SideEffectOpD::getEffects
// CHECK: "parameter"), 0, false, CustomResource::get());
def SideEffectOpD : TEST_Op<"side_effect_op_d",
    [MemoryEffects<[MemWrite<ParameterizedResource>]>]>;

// CHECK-LABEL: void SideEffectOpE::getEffects
// CHECK-NEXT: }
def SideEffectOpE : TEST_Op<"side_effect_op_e", [NoMemoryEffect]>;

// CHECK-LABEL: void SideEffectOpSegmented::getEffects
// CHECK: for (auto &operand : getODSOpOperands(0))
// CHECK-NEXT: effects.emplace_back(::bir::MemoryEffects::Read::get(), &operand,
// CHECK: for (auto &operand : getODSOpOperands(1))
// CHECK-NEXT: effects.emplace_back(::bir::MemoryEffects::Write::get(), &operand,
def SideEffectOpSegmented : TEST_Op<"segmented", [AttrSizedOperandSegments]> {
  let arguments = (ins Arg<Variadic<AnyValue>, "", [MemRead]>:$sources,
                        Arg<Optional<AnyValue>, "", [MemWrite]>:$dest);
}
