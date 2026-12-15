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
  Value tile =
      getStorage(load ? operands.outputs.front()
                      : std::get<Operands::Storage>(operands.inputs.front()));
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
  Value tile = getStorage(std::get<Operands::Storage>(operands.inputs.front()));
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

/// Interpret one packed byte group per row or column and extend it
/// before multiplication. The two inputs have independent signedness.
static Value extendBytes(OpBuilder &b, Value input, ArrayRef<int64_t> shape,
                         bool isSigned) {
  Value bytes = b.bitcast(b.getVectorType(shape, b.getI8Type()), input);
  auto type = b.getVectorType(shape, b.getI32Type());
  if (isSigned)
    return b.sext(type, bytes);
  return b.zext(type, bytes);
}

Instruction *X86::Lifter::liftTileIntegerProduct(bool lhsSigned,
                                                 bool rhsSigned) {
  Value tile = getStorage(operands.outputs.front());
  auto words = b.getVectorType({16, 16}, b.getI32Type());
  Value acc = b.bitcast(words, readOperand(0));

  // ACE forms an outer product of sixteen groups of four bytes. Keep
  // the byte position as the innermost reduction dimension.
  Value lhs = extendBytes(b, readOperand(1), {16, 1, 4}, lhsSigned);
  Value rhs = extendBytes(b, readOperand(2), {16, 4}, rhsSigned);
  auto shape = b.getVectorType({16, 16, 4}, b.getI32Type());
  Value product = b.mul(b.create<vector::Broadcast>(shape, lhs),
                        b.create<vector::Broadcast>(shape, rhs));
  Value sum = b.create<vector::MultiDimReduction>(
      vector::CombiningKind::ADD, product, acc, ArrayRef<int64_t>{2});
  return b.store(tile, b.bitcast(tile.getType(), sum));
}
