//===- X86AMX.cpp - Lift X86 tile operations ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "X86Lift.h"
#include "bir/Dialect/SCF/IR/SCFOps.h"
#include "bir/Dialect/Vector/IR/VectorOps.h"
#include "bir/IR/BuiltinOps.h"
#include "llvm/ADT/Sequence.h"

using namespace bir;

/// An E8M0 exponent of 127 represents a scale of one.
Value X86::Lifter::getInitialScales() {
  Value bytes = b.constant(b.getVectorType({128}, b.getI8Type()), 127);
  return b.bitcast(inst.arch->bsr0.getType(), bytes);
}

Instruction *X86::Lifter::liftBlockScales() {
  Value scales = inst.arch->bsr0;
  auto kind = inst.getIClass();
  if (kind == XED_ICLASS_BSRINIT)
    return b.store(scales, getInitialScales());
  if (kind == XED_ICLASS_BSRMOVF)
    return b.store(scales, join(readOperand(0), readOperand(1)));

  // The high half contains row scales, the low half column scales.
  auto half = b.getIntegerType(512);
  auto extract = [&](bool high) -> Value {
    Value value = b.load(scales);
    if (high)
      value = b.lshr(value, b.constant(scales.getType(), 512));
    return b.trunc(half, value);
  };
  bool high = kind == XED_ICLASS_BSRMOVH;
  if (getStorage(operands.outputs.front()) != scales)
    return writeOperand(0, extract(high));
  Value input = readOperand(0);
  Value result =
      high ? join(input, extract(false)) : join(extract(true), input);
  return b.store(scales, result);
}

/// A successful configuration change clears every byte of tile data,
/// even if the new palette and dimensions match the previous configuration.
Instruction *X86::Lifter::configureTiles(Value config) {
  SmallVector<Value, 10> dests{inst.arch->tilecfg};
  SmallVector<Value, 10> values{config};
  Value zero = b.constant(inst.arch->tmm[0].getType(), 0);
  for (Value tile : inst.arch->tmm) {
    dests.push_back(tile);
    values.push_back(zero);
  }
  dests.push_back(inst.arch->bsr0);
  values.push_back(getInitialScales());
  return b.parallelStore(dests, values);
}

Instruction *X86::Lifter::liftTileConfig() {
  Type type = inst.arch->tilecfg.getType();
  Value init = b.constant(type, 0);
  if (inst.getIClass() == XED_ICLASS_TILERELEASE)
    return configureTiles(init);
  if (inst.getIClass() == XED_ICLASS_STTILECFG)
    return writeOperand(0, b.load(inst.arch->tilecfg));

  Value config = readOperand(0);
  Value palette = b.trunc(b.getI8Type(), config);
  Value release = b.eq(palette, b.constant(b.getI8Type(), 0));
  Value valid = b.eq(palette, b.constant(b.getI8Type(), 1));

  // Palette 1 has eight 16-bit column counts at byte 16 and eight
  // 8-bit row counts at byte 48. A disabled tile has both counts zero.
  auto field = [&](unsigned offset, unsigned width) -> Value {
    Value shifted = b.lshr(config, b.constant(type, 8 * offset));
    auto lanes = b.getVectorType({8}, b.getIntegerType(width));
    return b.bitcast(lanes, b.trunc(b.getIntegerType(8 * width), shifted));
  };
  Value cols = field(16, 16);
  Value rows = field(48, 8);
  Value inRange = b.bitAnd(b.ult(cols, b.constant(cols.getType(), 65)),
                           b.ult(rows, b.constant(rows.getType(), 17)));
  Value paired = b.eq(b.eq(cols, b.constant(cols.getType(), 0)),
                      b.eq(rows, b.constant(rows.getType(), 0)));
  Value shapes = b.create<vector::Reduction>(vector::CombiningKind::AND,
                                             b.bitAnd(inRange, paired));
  APInt reserved = APInt::getBitsSet(512, 16, 128);
  reserved.setBits(256, 384);
  reserved.setBits(448, 512);
  Value mask = b.constant(b.getIntegerAttr(type, reserved));
  Value clear = b.eq(b.bitAnd(config, mask), init);
  valid = b.bitAnd(valid, b.bitAnd(shapes, clear));
  // ACE uses fixed 16 by 64-byte tiles. Its only nonzero field is
  // the palette byte, so compare the entire image.
  valid = b.bitOr(valid, b.eq(config, b.constant(type, 2)));
  // Palette zero ignores the rest of the image. A failing load must
  // preserve the old configuration and all eight data registers.
  return guardTransfer(b.bitOr(release, valid), [&] {
    configureTiles(b.select(release, init, config));
  });
}

/// Every completed tile operation resets TILECFG.start_row (byte one).
Value X86::Lifter::clearTileStart(Value config) {
  auto preserve = ~APInt::getBitsSet(512, 8, 16);
  return b.bitAnd(config,
                  b.constant(b.getIntegerAttr(config.getType(), preserve)));
}

Instruction *X86::Lifter::liftTileZero() {
  Value tile = getStorage(operands.outputs.front());
  Value cfg = inst.arch->tilecfg;
  return b.parallelStore({tile, cfg}, {b.constant(tile.getType(), 0),
                                       clearTileStart(b.load(cfg))});
}

Value X86::Lifter::getTileField(Value config, unsigned byte, unsigned width) {
  Value shift = b.constant(config.getType(), 8 * byte);
  return b.trunc(b.getIntegerType(width), b.lshr(config, shift));
}

/// Return the configured row count and number of bytes per row.
std::pair<Value, Value> X86::Lifter::getTileShape(Value config, Value tile) {
  ArrayRef<Value> tiles = inst.arch->tmm;
  auto it = llvm::find(tiles, tile);
  assert(it != tiles.end() && "expected a tile register");
  unsigned i = it - tiles.begin();
  Value fixed = b.eq(config, b.constant(config.getType(), 2));
  Value rows = getTileField(config, 48 + i, 8);
  Value bytes = getTileField(config, 16 + 2 * i, 16);
  return {b.select(fixed, b.constant(b.getI8Type(), 16), rows),
          b.select(fixed, b.constant(b.getI16Type(), 64), bytes)};
}

Instruction *X86::Lifter::liftTileTransfer() {
  auto kind = inst.getIClass();
  bool load = kind != XED_ICLASS_TILESTORED;
  const auto &mem = operands.memory;
  Value tile = load ? getStorage(operands.outputs.front()) : getInputStorage(0);
  auto type = cast<VectorType>(tile.getType());
  auto shape = type.getShape();
  auto offsetType = b.getVectorType(shape, mem.offsetType);
  auto broadcast = [&](Value x) -> Value {
    return b.create<vector::Broadcast>(type, x);
  };
  Value cfg = inst.arch->tilecfg;
  Value config = b.load(cfg);
  auto [rows, bytes] = getTileShape(config, tile);
  Value start = getTileField(config, 1, 8);

  // The missing index denotes a zero stride, so all rows can alias.
  Value row =
      b.create<vector::Step>(b.getVectorType({shape.front()}, b.getI8Type()));
  row = broadcast(
      b.bitcast(b.getVectorType({shape.front(), 1}, b.getI8Type()), row));
  Value col = broadcast(
      b.create<vector::Step>(b.getVectorType({shape.back()}, b.getI8Type())));
  Value offsets = b.zext(offsetType, col);
  if (mem.index) {
    Value stride = b.load(mem.index);
    if (mem.scale > 1)
      stride = b.mul(stride, mem.scale);
    Value strides = b.create<vector::Broadcast>(offsetType, stride);
    offsets = b.add(b.mul(b.zext(offsetType, row), strides), offsets);
  }
  Value ref, indices;
  std::tie(ref, indices) = getIndexedAddress(offsets);

  // A restarted load leaves earlier rows intact. Subsequent rows are
  // zero-filled outside the active rectangle. Stores touch only the
  // selected bytes in increasing row order.
  Value done = b.ult(row, broadcast(start));
  Value active = b.bitAnd(b.ult(row, broadcast(rows)),
                          b.ult(col, broadcast(b.trunc(b.getI8Type(), bytes))));
  active = b.bitAnd(active, b.bitXor(done, b.constant(done.getType(), 1)));
  if (!load)
    return b.create<scf::ExecuteRegion>([&](OpBuilder &, Location) {
      b.create<vector::Scatter>(ref, indices, active, b.load(tile));
      b.store(cfg, clearTileStart(config));
    });

  Value passThru = b.select(done, b.load(tile), b.constant(type, 0));
  auto data = b.create<vector::Gather>(ref, indices, active, passThru);
  // A T1 hint permits reuse outside the nearest cache level.
  if (kind == XED_ICLASS_TILELOADDT1 || kind == XED_ICLASS_TILELOADDRST1)
    data->setAttr("x86.locality", b.getI32IntegerAttr(2));
  if (kind == XED_ICLASS_TILELOADDRS || kind == XED_ICLASS_TILELOADDRST1)
    data->setAttr("x86.cache", b.getAttr<x86::ReadSharedAttr>());
  return b.parallelStore({tile, cfg}, {data, clearTileStart(config)});
}

/// Both immediate and register indices select one of sixteen positions.
Value X86::Lifter::getTileIndex() {
  if (auto imm = operands.getControlByte())
    return b.constant(b.getI8Type(), *imm & 15);
  Value index = readOperand(operands.inputs.size() - 1);
  return b.bitAnd(b.trunc(b.getI8Type(), index), b.constant(b.getI8Type(), 15));
}

Instruction *X86::Lifter::liftTileInsert(bool column) {
  Value old = readOperand(0);
  Value input = readOperand(1);
  Value index = getTileIndex();

  // ACE tiles have sixteen rows of sixteen dwords. A row update
  // broadcasts the source along the first dimension, a column update
  // along the second. Broadcast the selection mask in the other direction.
  auto words = b.getVectorType({16, 16}, b.getI32Type());
  auto indices = b.getVectorType({16}, b.getI8Type());
  Value steps = b.create<vector::Step>(indices);
  Value mask = b.eq(steps, b.create<vector::Broadcast>(indices, index));
  if (!column)
    mask = b.bitcast(b.getVectorType({16, 1}, b.getI1Type()), mask);
  mask = b.create<vector::Broadcast>(getMaskType(words), mask);
  auto source = column ? b.getVectorType({16, 1}, b.getI32Type())
                       : b.getVectorType({16}, b.getI32Type());
  Value data = b.create<vector::Broadcast>(words, b.bitcast(source, input));
  Value updated = b.select(mask, data, b.bitcast(words, old));
  return writeOperand(0, b.bitcast(old.getType(), updated));
}

Instruction *X86::Lifter::liftTileExtract() {
  Value tile = getInputStorage(0);
  Value config = b.load(inst.arch->tilecfg);
  auto [rows, bytes] = getTileShape(config, tile);
  Value index = getTileIndex();
  auto kind = inst.getIClass();
  bool convert = kind != XED_ICLASS_TILEMOVROW;
  auto lanes = b.getVectorType({convert ? 16 : 64}, b.getI8Type());
  auto type = convert ? b.getVectorType({16}, b.getI32Type()) : lanes;
  Value selected =
      b.create<vector::Broadcast>(b.getVectorType({1}, b.getI8Type()), index);
  Value row = b.create<vector::Shuffle>(
      b.load(tile), b.constant(tile.getType(), 0), selected);
  // Conversions consume only complete dwords from the selected row.
  if (convert)
    bytes = b.lshr(bytes, b.constant(b.getI16Type(), 2));
  Value inRow =
      b.ult(b.create<vector::Step>(lanes),
            b.create<vector::Broadcast>(lanes, b.trunc(b.getI8Type(), bytes)));
  Value enabled =
      b.create<vector::Broadcast>(getMaskType(type), b.ult(index, rows));
  Value data = b.select(b.bitAnd(enabled, inRow), b.bitcast(type, row),
                        b.constant(type, 0));
  if (convert) {
    // Row conversions always round to nearest, ties to even. FP16
    // retains subnormal outputs, whereas BF16 flushes them to zero.
    auto fp = b.getVectorType({16}, b.getF32Type());
    Value nearest = b.constant(b.getI2Type(), 0);
    if (kind == XED_ICLASS_TCVTROWD2PS) {
      data = b.sitofp(fp, data, nearest);
      data.getOwner()->setAttr("x86.sae", b.getUnitAttr());
    } else {
      bool bf16 = kind == XED_ICLASS_TCVTROWPS2BF16H ||
                  kind == XED_ICLASS_TCVTROWPS2BF16L;
      auto half =
          b.getVectorType({16}, bf16 ? b.getBF16Type() : b.getF16Type());
      Value result = b.truncf(half, b.bitcast(fp, data), nearest);
      result.getOwner()->setAttr("x86.sae", b.getUnitAttr());
      if (bf16)
        result.getOwner()->setAttr("x86.denormals",
                                   b.getAttr<x86::PreserveSignAttr>());
      data = b.zext(type,
                    b.bitcast(b.getVectorType({16}, b.getI16Type()), result));
      if (kind == XED_ICLASS_TCVTROWPS2BF16H ||
          kind == XED_ICLASS_TCVTROWPS2PHH)
        data = b.shl(data, b.constant(type, 16));
    }
  }
  Value dest = getStorage(operands.outputs.front());
  return b.parallelStore(
      {dest, inst.arch->tilecfg},
      {b.bitcast(dest.getType(), data), clearTileStart(config)});
}

/// Interpret one packed dword per row or column and extend its elements
/// before multiplication. The two inputs have independent signedness.
static Value extendTileIntegers(OpBuilder &b, Value input,
                                ArrayRef<int64_t> shape, bool isSigned) {
  auto element = b.getIntegerType(32 / shape.back());
  Value packed = b.bitcast(b.getVectorType(shape, element), input);
  auto type = b.getVectorType(shape, b.getI32Type());
  if (isSigned)
    return b.sext(type, packed);
  return b.zext(type, packed);
}

/// Mask off the rows and columns outside the active rectangle. All
/// operands of a tile multiplication are addressed in four-byte groups.
static Value activeTile(ImplicitLocOpBuilder &b, Value tile, Value rows,
                        Value bytes) {
  auto indices = b.getVectorType({16}, b.getI8Type());
  auto mask = b.getVectorType({16, 16}, b.getI1Type());
  auto range = [&](Value bound) -> Value {
    return b.ult(b.create<vector::Step>(indices),
                 b.create<vector::Broadcast>(indices, bound));
  };
  Value count =
      b.trunc(b.getI8Type(), b.lshr(bytes, b.constant(b.getI16Type(), 2)));
  Value row = b.bitcast(b.getVectorType({16, 1}, b.getI1Type()), range(rows));
  Value active = b.bitAnd(b.create<vector::Broadcast>(mask, row),
                          b.create<vector::Broadcast>(mask, range(count)));
  auto words = b.getVectorType({16, 16}, b.getI32Type());
  return b.select(active, b.bitcast(words, tile), b.constant(words, 0));
}

/// Check the dimensions before evaluating the product. XED has already
/// rejected overlapping tile registers. A and B have dimensions M x K
/// and K x N in dwords, and the accumulator has dimensions M x N.
Instruction *X86::Lifter::liftTileMultiply(
    llvm::function_ref<Value(Value, Value, Value)> multiply) {
  Value dest = getStorage(operands.outputs.front());
  Value lhs = getInputStorage(1);
  Value rhs = getInputStorage(2);
  Value cfg = inst.arch->tilecfg;
  Value config = b.load(cfg);
  Value rows, bytes;
  std::tie(rows, bytes) = getTileShape(config, dest);
  Value lhsRows, lhsBytes;
  std::tie(lhsRows, lhsBytes) = getTileShape(config, lhs);
  Value rhsRows, rhsBytes;
  std::tie(rhsRows, rhsBytes) = getTileShape(config, rhs);
  auto nonzero = [&](Value x) { return b.ult(b.constant(x.getType(), 0), x); };
  Value valid =
      b.bitAnd(nonzero(rows), b.bitAnd(nonzero(bytes), nonzero(rhsRows)));
  Value aligned =
      b.eq(b.trunc(b.getI2Type(), bytes), b.constant(b.getI2Type(), 0));
  valid = b.bitAnd(valid, aligned);
  valid = b.bitAnd(valid, b.eq(rows, lhsRows));
  valid = b.bitAnd(valid, b.eq(bytes, rhsBytes));
  valid = b.bitAnd(valid,
                   b.eq(lhsBytes, b.mul(b.zext(b.getI16Type(), rhsRows), 4)));
  return b.create<scf::If>(
      valid,
      [&](OpBuilder &, Location) {
        Value left = activeTile(b, b.load(lhs), lhsRows, lhsBytes);
        Value right = activeTile(b, b.load(rhs), rhsRows, rhsBytes);
        Value result = multiply(left, right, b.load(dest));
        Value data = activeTile(b, result, rows, bytes);
        b.parallelStore({dest, cfg}, {b.bitcast(dest.getType(), data),
                                      clearTileStart(config)});
      },
      [&](OpBuilder &, Location) { b.trap(b.constant(b.getI8Type(), 6)); });
}

Instruction *X86::Lifter::liftTileIntegerProduct(bool lhsSigned, bool rhsSigned,
                                                 unsigned width) {
  // ACE forms an outer product of ZMM groups. AMX additionally reduces
  // over K. Scaled outer products carry a scale-group immediate.
  bool outer = !isa<VectorType>(getInputStorage(1).getType());
  bool scaled = operands.inputs.size() > 3;
  auto multiply = [&](Value x, Value y, Value acc) -> Value {
    SmallVector<int64_t, 4> shape{16, 16, 32 / width};
    SmallVector<int64_t, 2> dims{2};
    if (!outer) {
      shape.insert(shape.begin() + 1, 16);
      dims = {1, 3};
    }
    auto products = b.getVectorType(shape, b.getI32Type());
    Value rhs = extendTileIntegers(b, y, ArrayRef<int64_t>(shape).drop_front(),
                                   rhsSigned);
    shape[shape.size() - 2] = 1;
    Value lhs = extendTileIntegers(b, x, shape, lhsSigned);
    Value product = b.mul(b.create<vector::Broadcast>(products, lhs),
                          b.create<vector::Broadcast>(products, rhs));
    auto words = b.getVectorType({16, 16}, b.getI32Type());
    Value init = acc ? b.bitcast(words, acc).getResult()
                     : b.constant(words, 0).getResult();
    return b.create<vector::MultiDimReduction>(vector::CombiningKind::ADD,
                                               product, init, dims);
  };
  if (!outer)
    return liftTileMultiply(multiply);
  Value tile = getStorage(operands.outputs.front());
  Value sum = multiply(readOperand(1), readOperand(2),
                       scaled ? Value() : readOperand(0));
  if (scaled) {
    // All four-byte and eight-nibble sums are exact in FP32.
    auto fp = b.getVectorType({16, 16}, b.getF32Type());
    Value dot = b.sitofp(fp, sum);
    dot.getOwner()->setAttr("x86.sae", b.getUnitAttr());
    // Each MX byte has six fractional bits, each MX nibble has none.
    return writeScaledTile(dot, width == 8 ? -12 : 0, /*allowE5M3=*/width == 4);
  }
  return b.store(tile, b.bitcast(tile.getType(), sum));
}

/// Widen packed elements before enabling DAZ on the FP32 arithmetic.
/// This preserves FP16 subnormals, while BF16 subnormals remain subnormal.
static Value extendTileFloats(OpBuilder &b, Value input,
                              ArrayRef<int64_t> shape, FloatType element) {
  Value narrow = b.bitcast(b.getVectorType(shape, element), input);
  Value wide = b.extf(b.getVectorType(shape, b.getF32Type()), narrow);
  wide.getOwner()->setAttr("x86.sae", b.getUnitAttr());
  return wide;
}

Instruction *X86::Lifter::liftTileHalfProduct(FloatType element) {
  auto pairs = b.getVectorType({16, 16, 2}, b.getF32Type());
  auto accumulate = [&](Value acc, Value sums) {
    // Negative zero is the additive identity for both signs of zero.
    auto type = b.getVectorType({16, 16}, b.getF32Type());
    Value dot = b.create<vector::MultiDimReduction>(
        vector::CombiningKind::ADD, sums, b.constant(type, -0.0),
        ArrayRef<int64_t>{2});
    setFlushToZeroEnvironment(dot);
    Value result = b.add(b.bitcast(type, acc), dot);
    setFlushToZeroEnvironment(result);
    return result;
  };
  if (!isa<VectorType>(getInputStorage(1).getType())) {
    // Rank-two outer products use just one pair of ZMM inputs. No
    // intermediate accumulator precedes the horizontal sum.
    Value lhs = extendTileFloats(b, readOperand(1), {16, 1, 2}, element);
    Value rhs = extendTileFloats(b, readOperand(2), {16, 2}, element);
    Value products = b.mul(b.create<vector::Broadcast>(pairs, lhs),
                           b.create<vector::Broadcast>(pairs, rhs));
    setFlushToZeroEnvironment(products);
    Value result = accumulate(readOperand(0), products);
    Value tile = getStorage(operands.outputs.front());
    return b.store(tile, b.bitcast(tile.getType(), result));
  }

  return liftTileMultiply([&](Value x, Value y, Value acc) -> Value {
    // Each dword holds the real part below the imaginary part. Compute
    // ar*br - ai*bi by negating ai, or ar*bi + ai*br by swapping br and bi.
    if (inst.getIClass() == XED_ICLASS_TCMMRLFP16PS)
      x = b.bitXor(x, b.constant(x.getType(), 0x80000000));
    if (inst.getIClass() == XED_ICLASS_TCMMIMFP16PS)
      y = b.fshl(y, y, b.constant(y.getType(), 16));

    // The two products in each dword accumulate in independent FMA
    // chains. Only combine the lanes after the last column of A.
    Value sums = b.constant(pairs, 0.0);
    Value flat = b.bitcast(b.getVectorType({256}, b.getI32Type()), x);
    for (int64_t k = 0; k < 16; ++k) {
      SmallVector<int64_t, 16> column;
      for (int64_t i = 0; i < 16; ++i)
        column.push_back(i * 16 + k);
      Value a = b.create<vector::Shuffle>(flat, b.constant(flat.getType(), 0),
                                          column);
      Value c = b.create<vector::Shuffle>(y, b.constant(y.getType(), 0),
                                          ArrayRef<int64_t>{k});
      Value lhs = extendTileFloats(b, a, {16, 1, 2}, element);
      Value rhs = extendTileFloats(b, c, {16, 2}, element);
      sums = b.fma(b.create<vector::Broadcast>(pairs, lhs),
                   b.create<vector::Broadcast>(pairs, rhs), sums);
      setFlushToZeroEnvironment(sums);
    }
    return accumulate(acc, sums);
  });
}

/// In both formats the left vector has sixteen rows. For FP64 it
/// occupies a register pair, and each tile row has only eight columns.
Instruction *X86::Lifter::liftTileOuterProduct(FloatType element) {
  int64_t cols = 512 / element.getWidth();
  auto type = b.getVectorType({16, cols}, element);
  auto row = b.getVectorType({cols}, element);
  Value x = readOperand(1);
  if (cols == 8) {
    auto indices = llvm::to_vector_of<int64_t>(llvm::seq(16));
    x = b.create<vector::Shuffle>(b.bitcast(row, x),
                                  b.bitcast(row, readOperand(2)), indices);
  }
  Value column = b.bitcast(b.getVectorType({16, 1}, element), x);
  Value y = b.bitcast(row, readOperand(operands.inputs.size() - 1));
  Value acc = b.bitcast(type, readOperand(0));
  Value result =
      b.fma(b.create<vector::Broadcast>(type, column),
            b.create<vector::Broadcast>(type, y), acc, getRoundingMode());
  setFloatEnvironment(result);
  Value tile = getStorage(operands.outputs.front());
  return b.store(tile, b.bitcast(tile.getType(), result));
}

/// FP8 dot products bypass MXCSR. Even the smallest finite E5M2
/// product (2^-32) is an exact, normal FP32 number. Move its binary
/// point by 32 places so all finite terms can be summed as integers.
static Value sumFP8Products(ImplicitLocOpBuilder &b, Value products,
                            ArrayRef<int64_t> dims) {
  auto quiet = [&](Value v) {
    v.getOwner()->setAttr("x86.sae", b.getUnitAttr());
    return v;
  };
  auto shape = cast<VectorType>(products.getType()).getShape();
  auto floats = b.getVectorType({16, 16}, b.getF32Type());
  auto sums = b.getVectorType({16, 16}, b.getIntegerType(128));
  auto integers = b.getVectorType(shape, b.getIntegerType(128));
  auto sum = [&](Value terms, Value zero) -> Value {
    return b.create<vector::MultiDimReduction>(vector::CombiningKind::ADD,
                                               terms, zero, dims);
  };
  Value shift = b.constant(getIntSameWidth(products.getType()), 32);
  Value scaled = quiet(b.ldexp(products, shift));
  Value terms = b.fptosiSat(integers, scaled);
  Value total = sum(terms, b.constant(sums, 0));
  Value rounded = quiet(b.sitofp(floats, total));
  Value dot = quiet(b.ldexp(rounded, b.constant(getIntSameWidth(floats), -32)));

  // An FP32 sum cannot overflow for finite FP8 inputs. It determines
  // the sign of infinite sums and detects invalid products or cancellation
  // of infinities. Its finite results are discarded.
  Value special = quiet(sum(products, b.constant(floats, 0.0)));
  return b.select(b.isFPClass(special, llvm::fcFinite), dot, special);
}

Instruction *X86::Lifter::liftTileFP8Product(FloatType lhs, FloatType rhs) {
  if (!isa<VectorType>(getInputStorage(1).getType())) {
    Value a = extendTileFloats(b, readOperand(1), {16, 1, 4}, lhs);
    Value c = extendTileFloats(b, readOperand(2), {16, 4}, rhs);
    auto type = b.getVectorType({16, 16, 4}, b.getF32Type());
    Value products = b.mul(b.create<vector::Broadcast>(type, a),
                           b.create<vector::Broadcast>(type, c));
    products.getOwner()->setAttr("x86.sae", b.getUnitAttr());
    // Both scales are powers of two. Moving the binary point here
    // leaves the significand of the rounded dot product unchanged.
    return writeScaledTile(sumFP8Products(b, products, {2}), /*bias=*/0,
                           /*allowE5M3=*/false);
  }
  return liftTileMultiply([&](Value x, Value y, Value acc) -> Value {
    Value a = extendTileFloats(b, x, {16, 16, 1, 4}, lhs);
    Value c = extendTileFloats(b, y, {16, 16, 4}, rhs);
    auto type = b.getVectorType({16, 16, 16, 4}, b.getF32Type());
    Value products = b.mul(b.create<vector::Broadcast>(type, a),
                           b.create<vector::Broadcast>(type, c));
    products.getOwner()->setAttr("x86.sae", b.getUnitAttr());
    Value dot = sumFP8Products(b, products, {1, 3});
    Value result = b.add(b.bitcast(dot.getType(), acc), dot);
    result.getOwner()->setAttr("x86.sae", b.getUnitAttr());

    // The accumulator retains subnormal inputs. Flush only the output,
    // preserving its sign, and canonicalize NaNs to FP32 indefinite.
    Type words = getIntSameWidth(result.getType());
    Value bits = b.bitcast(words, result);
    Value sign = b.bitAnd(bits, b.constant(words, 0x80000000));
    Value flushed =
        b.select(b.isFPClass(result, llvm::fcSubnormal), sign, bits);
    return b.select(b.isFPClass(result, llvm::fcNan),
                    b.constant(words, 0xffc00000), flushed);
  });
}

/// Select interleaved scale bytes from BSR0. The upper half holds
/// row scales and the lower half holds column scales. Apply the scales
/// to the dot product before adding the old FP32 accumulator.
Instruction *X86::Lifter::writeScaledTile(Value dot, int bias, bool allowE5M3) {
  unsigned imm =
      std::get<IntegerAttr>(operands.inputs[3]).getValue().getZExtValue();
  auto bytes = b.getVectorType({128}, b.getI8Type());
  auto matrix = b.getVectorType({16, 16}, b.getI8Type());
  Value scales = b.bitcast(bytes, b.load(inst.arch->bsr0));
  auto group = [&](unsigned start, bool column) -> Value {
    SmallVector<int64_t, 16> indices;
    for (unsigned i = 0; i < 16; ++i)
      indices.push_back(start + 4 * i);
    Value selected =
        b.create<vector::Shuffle>(scales, b.constant(bytes, 0), indices);
    if (column)
      selected = b.bitcast(b.getVectorType({16, 1}, b.getI8Type()), selected);
    return b.create<vector::Broadcast>(matrix, selected);
  };
  Value a = group(64 + (imm & 3), /*column=*/true);
  Value c = group((imm >> 3) & 3, /*column=*/false);
  Type words = getIntSameWidth(dot.getType());
  Value scaled;
  if (allowE5M3 && (imm & 0x40)) {
    // An E5M3 scale has at most four significant bits. Their product
    // and the rank-eight dot product fit together in the FP32 significand.
    auto format = b.getF8E5M3FNUType();
    Value rows = extendTileFloats(b, a, {16, 16}, format);
    Value cols = extendTileFloats(b, c, {16, 16}, format);
    Value factor = b.mul(rows, cols);
    factor.getOwner()->setAttr("x86.sae", b.getUnitAttr());
    scaled = b.mul(dot, factor);
  } else {
    // Combine both E8M0 exponents before scaling. Applying one at a
    // time can overflow even when the final result is representable.
    Value exp = b.add(b.zext(words, a), b.zext(words, c));
    scaled = b.ldexp(dot, b.sub(exp, 254 - bias));
  }
  setFlushToZeroEnvironment(scaled);
  Value result = b.add(b.bitcast(dot.getType(), readOperand(0)), scaled);
  setFlushToZeroEnvironment(result);
  Value nan = b.constant(matrix, 255);
  Value invalid = b.bitOr(b.eq(a, nan), b.eq(c, nan));
  invalid = b.bitOr(invalid, b.isFPClass(result, llvm::fcNan));
  Value bits = b.select(invalid, b.constant(words, 0xffc00000),
                        b.bitcast(words, result));
  Value tile = getStorage(operands.outputs.front());
  return b.store(tile, b.bitcast(tile.getType(), bits));
}

/// Finite E2M1 values are multiples of 1/2 with magnitude at most six.
/// The eight products and every partial sum are therefore exact in FP32.
Instruction *X86::Lifter::liftTileFP4Product() {
  auto element = b.getF4E2M1FNType();
  Value lhs = extendTileFloats(b, readOperand(1), {16, 1, 8}, element);
  Value rhs = extendTileFloats(b, readOperand(2), {16, 8}, element);
  auto type = b.getVectorType({16, 16, 8}, b.getF32Type());
  Value products = b.mul(b.create<vector::Broadcast>(type, lhs),
                         b.create<vector::Broadcast>(type, rhs));
  products.getOwner()->setAttr("x86.sae", b.getUnitAttr());
  Value zero = b.constant(b.getVectorType({16, 16}, b.getF32Type()), 0.0);
  Value dot = b.create<vector::MultiDimReduction>(
      vector::CombiningKind::ADD, products, zero, ArrayRef<int64_t>{2});
  dot.getOwner()->setAttr("x86.sae", b.getUnitAttr());
  return writeScaledTile(dot, /*bias=*/0, /*allowE5M3=*/true);
}
