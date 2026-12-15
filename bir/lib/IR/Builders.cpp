//===- Builders.cpp - Builders for creating IR ----------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "bir/IR/Builders.h"
#include "bir/IR/OpDefinition.h"

using namespace bir;

FloatType Builder::getF4E2M1FNType() { return FloatType::getF4E2M1FN(context); }

FloatType Builder::getF6E2M3FNType() { return FloatType::getF6E2M3FN(context); }

FloatType Builder::getF6E3M2FNType() { return FloatType::getF6E3M2FN(context); }

FloatType Builder::getF8E4M3FNType() { return FloatType::getF8E4M3FN(context); }

FloatType Builder::getF8E5M2Type() { return FloatType::getF8E5M2(context); }

FloatType Builder::getF8E5M3FNUType() {
  return FloatType::getF8E5M3FNU(context);
}

FloatType Builder::getBF16Type() { return FloatType::getBF16(context); }

FloatType Builder::getF16Type() { return FloatType::get(context, 16); }

FloatType Builder::getF32Type() { return FloatType::get(context, 32); }

FloatType Builder::getF64Type() { return FloatType::get(context, 64); }

FloatType Builder::getF80Type() { return FloatType::get(context, 80); }

IntegerType Builder::getI1Type() { return IntegerType::get(context, 1); }

IntegerType Builder::getI2Type() { return IntegerType::get(context, 2); }

IntegerType Builder::getI4Type() { return IntegerType::get(context, 4); }

IntegerType Builder::getI8Type() { return IntegerType::get(context, 8); }

IntegerType Builder::getI16Type() { return IntegerType::get(context, 16); }

IntegerType Builder::getI32Type() { return IntegerType::get(context, 32); }

IntegerType Builder::getI64Type() { return IntegerType::get(context, 64); }

IntegerType Builder::getIntegerType(unsigned width) {
  return IntegerType::get(context, width);
}

FunctionType Builder::getFunctionType(ArrayRef<Type> inputs,
                                      ArrayRef<Type> results) {
  return FunctionType::get(getContext(), inputs, results);
}

VectorType Builder::getVectorType(ArrayRef<int64_t> shape, Type elementType) {
  return VectorType::get(shape, elementType);
}

NoneType Builder::getNoneType() { return NoneType::get(context); }

IntegerAttr Builder::getIntegerAttr(Type type, int64_t value) {
  return IntegerAttr::get(type, value);
}

IntegerAttr Builder::getIntegerAttr(Type type, const APInt &value) {
  return IntegerAttr::get(type, value);
}

StringAttr Builder::getStringAttr(const Twine &bytes) {
  return StringAttr::get(context, bytes);
}

IntegerAttr Builder::getI8IntegerAttr(int8_t value) {
  return IntegerAttr::get(getI8Type(), APInt(8, value, /*isSigned=*/true));
}

IntegerAttr Builder::getI16IntegerAttr(int16_t value) {
  return IntegerAttr::get(getI16Type(), APInt(16, value, /*isSigned=*/true));
}

IntegerAttr Builder::getI32IntegerAttr(int32_t value) {
  return IntegerAttr::get(getI32Type(), APInt(32, value, /*isSigned=*/true));
}

IntegerAttr Builder::getI64IntegerAttr(int64_t value) {
  return IntegerAttr::get(getI64Type(), APInt(64, value, /*isSigned=*/true));
}

void impl::ensureRegionTerminator(
    Region &region, OpBuilder &builder, Location loc,
    llvm::function_ref<Instruction *(OpBuilder &, Location)>
        buildTerminatorOp) {
  OpBuilder::InsertionGuard guard(builder);
  if (region.empty())
    builder.createBlock(&region);

  Block &block = region.back();
  if (!block.empty() && block.back().hasTrait<OpTrait::IsTerminator>())
    return;

  builder.setInsertionPointToEnd(&block);
  builder.insert(buildTerminatorOp(builder, loc));
}

/// Create a simple OpBuilder and forward to the OpBuilder version of this
/// function.
void impl::ensureRegionTerminator(
    Region &region, Builder &builder, Location loc,
    llvm::function_ref<Instruction *(OpBuilder &, Location)>
        buildTerminatorOp) {
  OpBuilder opBuilder(builder.getContext());
  ensureRegionTerminator(region, opBuilder, loc, buildTerminatorOp);
}
