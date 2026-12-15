//===- X86AMX.cpp - Lift X86 tile operations ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "X86Lift.h"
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
