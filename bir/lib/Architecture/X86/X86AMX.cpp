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

/// A successful configuration change clears every byte of tile data,
/// even if the new palette and dimensions match the previous configuration.
Instruction *X86::Lifter::configureTiles(Value config) {
  SmallVector<Value, 9> dests{inst.arch->tilecfg};
  SmallVector<Value, 9> values{config};
  Value zero = b.constant(inst.arch->tmm[0].getType(), 0);
  for (Value tile : inst.arch->tmm) {
    dests.push_back(tile);
    values.push_back(zero);
  }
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
  return {getTileField(config, 48 + i, 8),
          getTileField(config, 16 + 2 * i, 16)};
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
