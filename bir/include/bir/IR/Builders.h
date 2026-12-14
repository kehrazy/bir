//===- Builders.h - Expression builders -------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_BUILDERS_H
#define BIR_IR_BUILDERS_H

#include "bir/IR/BIRContext.h"
#include "bir/IR/BuiltinAttributes.h"
#include "bir/IR/BuiltinTypes.h"
#include "bir/IR/Instruction.h"
#include "bir/IR/Location.h"

namespace bir {
class Add;
class Constant;
class Load;
class Mul;
class Store;
class Sub;

class Builder {
public:
  explicit Builder(BIRContext *context) : context(context) {}

  BIRContext *getContext() const { return context; }

  Location getUnknownLoc() { return UnknownLoc::get(context); }

  IntegerType getI1Type();
  IntegerType getI2Type();
  IntegerType getI4Type();
  IntegerType getI8Type();
  IntegerType getI16Type();
  IntegerType getI32Type();
  IntegerType getI64Type();
  IntegerType getIntegerType(unsigned width);
  NoneType getNoneType();

  /// Get or construct an instance of the type `Ty` with provided arguments.
  template <typename Ty, typename... Args>
  Ty getType(Args &&...args) {
    return Ty::get(context, std::forward<Args>(args)...);
  }

  /// Get or construct an instance of the attribute `Attr` with provided
  /// arguments.
  template <typename Attr, typename... Args>
  Attr getAttr(Args &&...args) {
    return Attr::get(context, std::forward<Args>(args)...);
  }

  NamedAttribute getNamedAttr(StringRef name, Attribute value) {
    return NamedAttribute(name, value);
  }
  DictionaryAttr getDictionaryAttr(ArrayRef<NamedAttribute> value) {
    return DictionaryAttr::get(context, value);
  }

  IntegerAttr getIntegerAttr(Type type, int64_t value);
  IntegerAttr getIntegerAttr(Type type, const APInt &value);
  StringAttr getStringAttr(const Twine &bytes);

  IntegerAttr getI8IntegerAttr(int8_t value);
  IntegerAttr getI16IntegerAttr(int16_t value);
  IntegerAttr getI32IntegerAttr(int32_t value);
  IntegerAttr getI64IntegerAttr(int64_t value);

private:
  BIRContext *context;
};

class OpBuilder : public Builder {
public:
  using Builder::Builder;

  Constant constant(Type type, int64_t value);
  Load load(Value source);
  Store store(Value destination, Value source);

  Add add(Value lhs, Value rhs);
  Add add(Value lhs, int64_t rhs);
  Add add(int64_t lhs, Value rhs);
  Sub sub(Value lhs, Value rhs);
  Sub sub(Value lhs, int64_t rhs);
  Sub sub(int64_t lhs, Value rhs);
  Mul mul(Value lhs, Value rhs);
  Mul mul(Value lhs, int64_t rhs);
  Mul mul(int64_t lhs, Value rhs);

  Instruction *create(const InstructionState &state) {
    assert(state.name.getContext() == getContext() && "foreign instruction");
    return Instruction::create(state);
  }
};
} // namespace bir

#endif // BIR_IR_BUILDERS_H
