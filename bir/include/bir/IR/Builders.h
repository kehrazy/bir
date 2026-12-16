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
#include "bir/Interfaces/FlagInterfaces.h"
#include "llvm/ADT/FloatingPointMode.h"

namespace bir {
/// Clamp integer sums and differences to the range of each element.
enum class Saturation { Signed, Unsigned };

class AShr;
class Add;
class AddCarry;
class And;
class Atan2;
class Bitcast;
class BitReverse;
class Call;
class Constant;
class Cos;
class CountLeadingZeros;
class CountTrailingZeros;
class CtPop;
class Deref;
class Div;
class DivSI;
class DivUI;
class Eq;
class Exchange;
class Exp2;
class Exp2M1;
class ExtF;
class FMA;
class Frexp;
class FPToSI;
class FPToSISat;
class FPToUI;
class FPToUISat;
class FShl;
class FShr;
class IPowI;
class IsFPClass;
class Jump;
class LShr;
class Ldexp;
class Load;
class Log2;
class Log2P1;
class Lt;
class MaximumF;
class MaximumNumF;
class MaxSI;
class MaxUI;
class MinimumF;
class MinimumNumF;
class MinSI;
class MinUI;
class Mul;
class MulSIExtended;
class MulUIExtended;
class NearbyInt;
class Neg;
class Nop;
class Or;
class ParallelStore;
class RemSI;
class RemUI;
class Rint;
class Return;
class Rsqrt;
class SExt;
class SIToFP;
class SLt;
class Select;
class Shl;
class Sin;
class Sqrt;
class Store;
class Sub;
class SubBorrow;
class Tan;
class Trap;
class Trunc;
class TruncF;
class UIToFP;
class ULt;
class Unknown;
class Xor;
class ZExt;

class Builder {
public:
  explicit Builder(BIRContext *context) : context(context) {}

  BIRContext *getContext() const { return context; }

  Location getUnknownLoc() const { return UnknownLoc::get(context); }

  FloatType getF4E2M1FNType();
  FloatType getF6E2M3FNType();
  FloatType getF6E3M2FNType();
  FloatType getF8E4M3FNType();
  FloatType getF8E5M2Type();
  FloatType getF8E5M3FNUType();
  FloatType getBF16Type();
  FloatType getF16Type();
  FloatType getF32Type();
  FloatType getF64Type();
  FloatType getF80Type();
  IntegerType getI1Type();
  IntegerType getI2Type();
  IntegerType getI4Type();
  IntegerType getI8Type();
  IntegerType getI16Type();
  IntegerType getI32Type();
  IntegerType getI64Type();
  IntegerType getIntegerType(unsigned width);
  FunctionType getFunctionType(ArrayRef<Type> inputs, ArrayRef<Type> results);
  VectorType getVectorType(ArrayRef<int64_t> shape, Type elementType);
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
  UnitAttr getUnitAttr() { return UnitAttr::get(context); }
  ArrayAttr getArrayAttr(ArrayRef<Attribute> values) {
    return ArrayAttr::get(context, values);
  }
  DenseI32ArrayAttr getDenseI32ArrayAttr(ArrayRef<int32_t> values) {
    return DenseI32ArrayAttr::get(context, values);
  }

  DenseI64ArrayAttr getDenseI64ArrayAttr(ArrayRef<int64_t> values) {
    return DenseI64ArrayAttr::get(context, values);
  }
  DictionaryAttr getDictionaryAttr(ArrayRef<NamedAttribute> value) {
    return DictionaryAttr::get(context, value);
  }

  FloatAttr getFloatAttr(FloatType type, double value) {
    return FloatAttr::get(type, value);
  }
  FloatAttr getFloatAttr(FloatType type, const APFloat &value) {
    return FloatAttr::get(type, value);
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
  /// Base class for listeners.
  struct ListenerBase {
    /// The kind of listener.
    enum class Kind {
      /// OpBuilder::Listener or user-derived class.
      OpBuilderListener = 0,

      /// RewriterBase::Listener or user-derived class.
      RewriterBaseListener = 1
    };

    Kind getKind() const { return kind; }

  protected:
    ListenerBase(Kind kind) : kind(kind) {}

  private:
    const Kind kind;
  };

  /// This class represents a listener that may be used to hook into various
  /// actions within an OpBuilder.
  struct Listener : public ListenerBase {
    Listener() : ListenerBase(ListenerBase::Kind::OpBuilderListener) {}

    virtual ~Listener() = default;

  protected:
    Listener(Kind kind) : ListenerBase(kind) {}
  };

  /// Sets the listener of this builder to the one provided.
  void setListener(Listener *newListener) { listener = newListener; }

  /// Returns the current listener of this builder, or nullptr if this builder
  /// doesn't have a listener.
  Listener *getListener() const { return listener; }

  explicit OpBuilder(BIRContext *ctx, Listener *listener = nullptr)
      : Builder(ctx), listener(listener) {}
  explicit OpBuilder(Instruction *op, Listener *listener = nullptr)
      : OpBuilder(op->getContext(), listener) {}

  /// Restore the builder's insertion point on leaving a nested body.
  class InsertionGuard {
  public:
    explicit InsertionGuard(OpBuilder &builder)
        : builder(builder), block(builder.block), point(builder.insertPoint) {}
    InsertionGuard(const InsertionGuard &) = delete;
    InsertionGuard &operator=(const InsertionGuard &) = delete;
    ~InsertionGuard() {
      builder.block = block;
      builder.insertPoint = point;
    }

  private:
    OpBuilder &builder;
    Block *block;
    Block::iterator point;
  };

  Block *getInsertionBlock() const { return block; }
  Block::iterator getInsertionPoint() const { return insertPoint; }
  void clearInsertionPoint() { block = nullptr; }
  void setInsertionPoint(Block *newBlock, Block::iterator point) {
    block = newBlock;
    insertPoint = point;
  }
  void setInsertionPoint(Instruction *op) {
    assert(op->getBlock() && "expected a linked instruction");
    setInsertionPoint(op->getBlock(), op->getIterator());
  }
  void setInsertionPointToStart(Block *block) {
    setInsertionPoint(block, block->begin());
  }
  void setInsertionPointToEnd(Block *block) {
    setInsertionPoint(block, block->end());
  }
  Block *createBlock(Region *region) {
    Block *body = &region->emplaceBlock();
    setInsertionPointToEnd(body);
    return body;
  }
  Instruction *insert(Instruction *op) {
    if (op && block)
      block->insert(insertPoint, op);
    return op;
  }

  /// Location used by generated builders when the caller omits it.
  Location getLoc() const {
    return curLoc ? Location(curLoc) : getUnknownLoc();
  }

  Unknown unknown(Type type);
  Constant constant(IntegerAttr value);
  Constant constant(FloatAttr value);
  template <typename T>
  std::enable_if_t<std::is_floating_point_v<T>, Constant> constant(T value);
  template <typename T>
  std::enable_if_t<std::is_floating_point_v<T>, Constant> constant(Type type,
                                                                   T value);
  Constant constant(Type type, int64_t value);
  Deref deref(Type elementType, Value address);
  Load load(Value source);
  Store store(Value destination, Value source);
  ParallelStore parallelStore(ValueRange destinations, ValueRange sources);
  Exchange exchange(Value lhs, Value rhs);

  Add add(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  Add add(Value lhs, Value rhs, Value roundingMode);
  Add add(Value lhs, Value rhs, Saturation saturation);
  template <typename T>
  std::enable_if_t<std::is_arithmetic_v<T>, Add>
  add(Value lhs, T rhs, FlagWriteAttrInterface flags = nullptr);
  template <typename T>
  std::enable_if_t<std::is_arithmetic_v<T>, Add>
  add(T lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  Sub sub(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  Sub sub(Value lhs, Value rhs, Value roundingMode);
  Sub sub(Value lhs, Value rhs, Saturation saturation);
  template <typename T>
  std::enable_if_t<std::is_arithmetic_v<T>, Sub>
  sub(Value lhs, T rhs, FlagWriteAttrInterface flags = nullptr);
  template <typename T>
  std::enable_if_t<std::is_arithmetic_v<T>, Sub>
  sub(T lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  Mul mul(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  Mul mul(Value lhs, Value rhs, Value roundingMode);
  template <typename T>
  std::enable_if_t<std::is_arithmetic_v<T>, Mul>
  mul(Value lhs, T rhs, FlagWriteAttrInterface flags = nullptr);
  template <typename T>
  std::enable_if_t<std::is_arithmetic_v<T>, Mul>
  mul(T lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);

  MulSIExtended mulsiExtended(Value lhs, Value rhs,
                              FlagWriteAttrInterface flags = nullptr);
  MulUIExtended muluiExtended(Value lhs, Value rhs,
                              FlagWriteAttrInterface flags = nullptr);
  DivSI divsi(Value lhs, Value rhs);
  DivUI divui(Value lhs, Value rhs);
  RemSI remsi(Value lhs, Value rhs);
  RemUI remui(Value lhs, Value rhs);
  IsFPClass isFPClass(Value input, llvm::FPClassTest classes);
  Eq eq(Value lhs, Value rhs);
  Lt lt(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  SLt slt(Value lhs, Value rhs);
  ULt ult(Value lhs, Value rhs);
  ExtF extf(Type type, Value input);
  TruncF truncf(Type type, Value input, Value roundingMode = {});
  SIToFP sitofp(Type type, Value input, Value roundingMode = {});
  UIToFP uitofp(Type type, Value input, Value roundingMode = {});
  FPToSI fptosi(Type type, Value input, Value roundingMode = {});
  FPToUI fptoui(Type type, Value input, Value roundingMode = {});
  FPToSISat fptosiSat(Type type, Value input, Value roundingMode = {});
  FPToUISat fptouiSat(Type type, Value input, Value roundingMode = {});
  ZExt zext(Type type, Value input);
  SExt sext(Type type, Value input);
  Trunc trunc(Type type, Value input);
  Bitcast bitcast(Type type, Value input);
  Select select(Value condition, Value trueValue, Value falseValue);

  And bitAnd(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  Or bitOr(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  Xor bitXor(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);

  FShl fshl(Value high, Value low, Value count,
            FlagWriteAttrInterface flags = nullptr);
  FShr fshr(Value high, Value low, Value count,
            FlagWriteAttrInterface flags = nullptr);
  Shl shl(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  IPowI ipowi(Value base, Value exponent);
  MaximumF maximumf(Value lhs, Value rhs);
  MinimumF minimumf(Value lhs, Value rhs);
  MaximumNumF maximumnumf(Value lhs, Value rhs);
  MinimumNumF minimumnumf(Value lhs, Value rhs);
  MaxSI maxsi(Value lhs, Value rhs);
  MaxUI maxui(Value lhs, Value rhs);
  MinSI minsi(Value lhs, Value rhs);
  MinUI minui(Value lhs, Value rhs);
  LShr lshr(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);
  AShr ashr(Value lhs, Value rhs, FlagWriteAttrInterface flags = nullptr);

  Div div(Value lhs, Value rhs, Value roundingMode = {});
  template <typename T>
  std::enable_if_t<std::is_arithmetic_v<T>, Div> div(Value lhs, T rhs);
  template <typename T>
  std::enable_if_t<std::is_arithmetic_v<T>, Div> div(T lhs, Value rhs);
  Frexp frexp(Value input);
  Ldexp ldexp(Value input, Value exponent, Value roundingMode = {});
  Exp2 exp2(Value input, Value roundingMode = {});
  Exp2M1 exp2m1(Value input, Value roundingMode = {});
  Log2 log2(Value input, Value roundingMode = {});
  Log2P1 log2p1(Value input, Value roundingMode = {});
  Atan2 atan2(Value y, Value x, Value roundingMode = {});
  Cos cos(Value input, Value roundingMode = {});
  Sin sin(Value input, Value roundingMode = {});
  Tan tan(Value input, Value roundingMode = {});
  Rsqrt rsqrt(Value input, Value roundingMode = {});
  Sqrt sqrt(Value input, Value roundingMode = {});
  Rint rint(Value input, Value roundingMode = {});
  NearbyInt nearbyint(Value input, Value roundingMode = {});
  FMA fma(Value lhs, Value rhs, Value addend, Value roundingMode = {});

  Call call(Value target);
  Nop nop();
  Trap trap(Value code);

  CountLeadingZeros ctlz(Value input, FlagWriteAttrInterface flags = nullptr);
  Neg neg(Value input);
  BitReverse bitReverse(Value input);
  CountTrailingZeros cttz(Value input, FlagWriteAttrInterface flags = nullptr);
  CtPop ctpop(Value input, FlagWriteAttrInterface flags = nullptr);

  AddCarry addCarry(Value lhs, Value rhs, Value carry,
                    FlagWriteAttrInterface flags = nullptr);
  SubBorrow subBorrow(Value lhs, Value rhs, Value carry,
                      FlagWriteAttrInterface flags = nullptr);

  Jump jump(uint64_t address);
  Jump jump(Value target);
  Return ret(Value value = {});

  Instruction *clone(Instruction &op, IRMapping &mapper) {
    return insert(op.clone(mapper));
  }
  Instruction *clone(Instruction &op) { return insert(op.clone()); }

  Instruction *create(const InstructionState &state) {
    assert(state.name.getContext() == getContext() && "foreign instruction");
    return insert(Instruction::create(state));
  }

private:
  Block *block = nullptr;
  Block::iterator insertPoint;

protected:
  Listener *listener;
  LocationAttr curLoc;
};

/// An OpBuilder with an implicit location for nested expressions.
class ImplicitLocOpBuilder : public OpBuilder {
public:
  explicit ImplicitLocOpBuilder(Location loc)
      : ImplicitLocOpBuilder(loc, loc.getContext()) {}

  template <typename... T>
  ImplicitLocOpBuilder(Location loc, T &&...operands)
      : OpBuilder(std::forward<T>(operands)...) {
    setLoc(loc);
  }

  void setLoc(Location loc) {
    assert(loc.getContext() == getContext() && "foreign location");
    curLoc = loc;
  }

  using OpBuilder::create;

  template <typename OpTy, typename... Args>
  OpTy create(Args &&...args) {
    return OpTy::create(*this, getLoc(), std::forward<Args>(args)...);
  }

  InFlightDiagnostic emitError(const Twine &message = {}) {
    return bir::emitError(getLoc(), message);
  }
  InFlightDiagnostic emitWarning(const Twine &message = {}) {
    return bir::emitWarning(getLoc(), message);
  }
  InFlightDiagnostic emitRemark(const Twine &message = {}) {
    return bir::emitRemark(getLoc(), message);
  }
};
} // namespace bir

#endif // BIR_IR_BUILDERS_H
