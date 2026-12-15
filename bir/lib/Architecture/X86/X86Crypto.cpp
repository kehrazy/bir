//===- X86Crypto.cpp - Lift X86 polynomial and cryptographic operations ---===//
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
#include "llvm/ADT/bit.h"
#include "llvm/Support/CRC.h"
#include <array>

using namespace bir;

Instruction *X86::Lifter::liftCRC32() {
  Value seed = readOperand(0);
  Type dest = seed.getType();
  if (dest != b.getI32Type())
    seed = b.trunc(b.getI32Type(), seed);
  Value data = readOperand(1);
  auto type = cast<IntegerType>(data.getType());
  unsigned width = type.getWidth();

  // The reflected CRC update is linear over GF(2). Compute one column
  // per input bit with LLVM's CRC helper. XOR the selected columns so the
  // tree stays shallow even for a full quadword update.
  constexpr uint32_t polynomial = 0x82f63b78; // Reflected Castagnoli.
  APInt columns(width * 32, 0);
  for (unsigned i = 0; i < width; ++i) {
    uint32_t column = llvm::calculateReflectedCRC32(0, uint64_t(1) << i,
                                                    width / 8, polynomial);
    columns.insertBits(column, i * 32, 32);
  }
  auto lanes = b.getVectorType({width}, b.getI32Type());
  auto packed = b.getIntegerType(columns.getBitWidth());
  Value basis = b.bitcast(lanes, b.constant(b.getIntegerAttr(packed, columns)));

  Value carry = seed;
  if (width < 32)
    carry = b.trunc(type, seed);
  else if (width > 32)
    carry = b.zext(type, seed);
  Value mask = b.bitcast(getMaskType(lanes), b.bitXor(data, carry));
  Value terms = b.select(mask, basis, b.constant(lanes, 0));
  Value crc = b.create<vector::Reduction>(vector::CombiningKind::XOR, terms);
  // For sub-dword inputs the high seed bits bypass the polynomial.
  if (width < 32)
    crc = b.bitXor(crc, b.lshr(seed, b.constant(b.getI32Type(), width)));
  if (dest != b.getI32Type())
    crc = b.zext(dest, crc);
  return writeOperand(0, crc);
}

/// Form one row of partial products per multiplier bit. Each column holds
/// an independent double-width product. XOR is bitwise, so a reduction
/// over packed rows cannot carry into a neighboring column.
static Value carrylessMultiply(ImplicitLocOpBuilder &b, Value x, Value y) {
  auto type = cast<VectorType>(x.getType());
  unsigned lanes = type.getShape().front();
  unsigned width = cast<IntegerType>(type.getElementType()).getWidth();
  auto wide = b.getIntegerType(2 * width);
  auto row = b.getVectorType({lanes}, wide);
  auto products = b.getVectorType({width, lanes}, wide);
  auto splat = [&](Value value) -> Value {
    return b.create<vector::Broadcast>(products, b.zext(row, value));
  };
  Value steps = b.create<vector::Step>(b.getVectorType({width}, wide));
  Value column = b.bitcast(b.getVectorType({width, 1}, wide), steps);
  Value shift = b.create<vector::Broadcast>(products, column);
  Value bit = b.trunc(getMaskType(products), b.lshr(splat(y), shift));
  Value partial =
      b.select(bit, b.shl(splat(x), shift), b.constant(products, 0));
  auto rows = b.getVectorType({width}, b.getIntegerType(lanes * 2 * width));
  return b.create<vector::Reduction>(vector::CombiningKind::XOR,
                                     b.bitcast(rows, partial));
}

Instruction *X86::Lifter::liftCarrylessMultiply() {
  Value dest = getStorage(operands.outputs.front());
  unsigned width = cast<IntegerType>(dest.getType()).getWidth();
  auto words = b.getVectorType({width / 64}, b.getI64Type());
  unsigned control = *operands.getControlByte();
  Value x = selectFromPairs(readOperand(0, words), control & 1);
  Value y = selectFromPairs(readOperand(1, words), control & 16);
  return b.store(dest, carrylessMultiply(b, x, y));
}

/// Apply a byte lookup independently to each lane. The table is a value,
/// so no memory access is introduced by the substitution.
static Value lookupBytes(ImplicitLocOpBuilder &b, Value indices,
                         const APInt &table) {
  auto packed = b.getIntegerType(table.getBitWidth());
  auto bytes = b.getVectorType({table.getBitWidth() / 8}, b.getI8Type());
  auto data = b.bitcast(bytes, b.constant(b.getIntegerAttr(packed, table)));
  return b.create<vector::Shuffle>(data, b.constant(bytes, 0), indices);
}

/// Reduce a polynomial modulo x^8 + x^4 + x^3 + x + 1.
static constexpr uint8_t reduceGF(uint16_t polynomial) {
  for (int i = 7; i >= 0; --i)
    if (polynomial & (0x100 << i))
      polynomial ^= 0x11b << i;
  return polynomial;
}

Instruction *X86::Lifter::liftGFMultiply() {
  auto bytes = operands.vectorType;
  auto words = b.getVectorType(bytes.getShape(), b.getI16Type());
  Value product = carrylessMultiply(b, readOperand(0), readOperand(1));
  Value wide = b.bitcast(words, product);
  Value low = b.trunc(bytes, wide);
  Value high = b.trunc(bytes, b.lshr(wide, b.constant(words, 8)));

  // The product has degree at most 14. Only the seven high coefficients
  // need reducing. The low byte contributes directly to the remainder.
  APInt table(128 * 8, 0);
  for (unsigned i = 0; i < 128; ++i)
    table.insertBits(reduceGF(i << 8), 8 * i, 8);
  return writeOperand(0, b.bitXor(low, lookupBytes(b, high, table)));
}

/// Pair each power of a generator of GF(256) with its reciprocal. The
/// substitution tables define the inverse of zero to be zero.
template <typename NextPower>
static constexpr auto getFieldInverses(NextPower next) {
  std::array<uint8_t, 256> powers = {1};
  for (unsigned i = 1; i < 256; ++i)
    powers[i] = next(powers[i - 1]);
  std::array<uint8_t, 256> inverse = {};
  for (unsigned i = 0; i < 255; ++i)
    inverse[powers[i]] = powers[255 - i];
  return inverse;
}

// Three generates the multiplicative group in the AES polynomial basis.
static constexpr auto gfInverses =
    getFieldInverses([](unsigned x) { return reduceGF(x ^ (x << 1)); });

static APInt packBytes(ArrayRef<uint8_t> bytes) {
  APInt result(8 * bytes.size(), 0);
  for (auto [i, byte] : llvm::enumerate(bytes))
    result.insertBits(byte, 8 * i, 8);
  return result;
}

Instruction *X86::Lifter::liftGFAffine(bool inverse) {
  auto bytes = operands.vectorType;
  Value data = readOperand(0);
  if (inverse)
    data = lookupBytes(b, data, packBytes(gfInverses));

  // Each byte of the qword is a matrix row. Replicate the input over the
  // rows and take the parity of each dot product. Row 7 supplies bit 0.
  Value matrix = readQWordPerByte(1, bytes);
  Value columns = b.mul(b.zext(matrix.getType(), data), 0x0101010101010101);
  auto rows = b.getVectorType({8 * bytes.getShape().front()}, b.getI8Type());
  Value bits = b.ctpop(b.bitcast(rows, b.bitAnd(matrix, columns)));
  Value parity = b.trunc(getMaskType(rows), bits);
  Value result = b.bitReverse(b.bitcast(bytes, parity));
  return writeOperand(
      0, b.bitXor(result, b.constant(bytes, *operands.getControlByte())));
}

/// FIPS 197, section 5.1.1. Apply the fixed affine map to each inverse.
static constexpr auto sBox = [] {
  std::array<uint8_t, 256> table = {};
  for (unsigned i = 0; i < 256; ++i) {
    uint8_t x = gfInverses[i];
    table[i] = x ^ llvm::rotl(x, 1) ^ llvm::rotl(x, 2) ^ llvm::rotl(x, 3) ^
               llvm::rotl(x, 4) ^ 0x63;
  }
  return table;
}();

Instruction *X86::Lifter::liftAESKeyGenAssist() {
  // Select words 1 and 3. Each contributes SubWord followed by its
  // one-byte rotation with the round constant in the least significant byte.
  Value input = readOperand(0);
  static constexpr int64_t mask[] = {4,  5,  6,  7,  5,  6,  7,  4,
                                     12, 13, 14, 15, 13, 14, 15, 12};
  Value words =
      b.create<vector::Shuffle>(input, b.constant(input.getType(), 0), mask);
  Value substituted = lookupBytes(b, words, packBytes(sBox));
  auto halves = b.getVectorType({2}, b.getI64Type());
  auto rcon = b.constant(halves, int64_t(*operands.getControlByte()) << 32);
  return writeOperand(0, b.bitXor(b.bitcast(halves, substituted), rcon));
}

/// Expand the circulant matrix in FIPS 197 sections 5.1.3 and 5.3.3
/// into a linear map on the 32 bits of one column. Each input bit selects
/// the product of a matrix coefficient and a single power of x.
static APInt getMixColumnsMatrix(bool inverse) {
  constexpr uint8_t forward[] = {2, 3, 1, 1};
  constexpr uint8_t backward[] = {14, 11, 13, 9};
  const auto *coefficients = inverse ? backward : forward;
  APInt matrix(32 * 32, 0);
  for (unsigned row = 0; row < 4; ++row) {
    for (unsigned input = 0; input < 32; ++input) {
      unsigned coefficient = coefficients[(input / 8 + 4 - row) % 4];
      unsigned product = reduceGF(coefficient << (input % 8));
      for (unsigned bit = 0; bit < 8; ++bit)
        if (product & (1u << bit))
          matrix.setBit(32 * (8 * row + bit) + input);
    }
  }
  return matrix;
}

/// Apply a linear transformation over GF(2) to each four-byte column.
static Value transformColumns(ImplicitLocOpBuilder &b, Value input,
                              const APInt &coefficients) {
  auto type = cast<VectorType>(input.getType());
  unsigned columns = type.getShape().front() / 4;
  auto rows = b.getVectorType({32}, b.getI32Type());
  auto words = b.getVectorType({columns, 1}, b.getI32Type());
  auto shape = b.getVectorType({columns, 32}, b.getI32Type());

  // Replicate one column across each row and one matrix across all
  // columns. The parity of each masked column is one result bit.
  auto matrix = b.getIntegerAttr(b.getIntegerType(1024), coefficients);
  Value masks =
      b.create<vector::Broadcast>(shape, b.bitcast(rows, b.constant(matrix)));
  Value data = b.create<vector::Broadcast>(shape, b.bitcast(words, input));
  Value bits = b.trunc(getMaskType(shape), b.ctpop(b.bitAnd(data, masks)));
  return b.bitcast(type, bits);
}

Value X86::Lifter::mixColumns(Value input, bool inverse) {
  return transformColumns(b, input, getMixColumnsMatrix(inverse));
}

Instruction *X86::Lifter::liftAESRound(bool inverse, bool last) {
  static constexpr auto inverseSBox = [] {
    std::array<uint8_t, 256> table = {};
    for (unsigned i = 0; i < 256; ++i)
      table[sBox[i]] = i;
    return table;
  }();

  // ShiftRows operates within each independent 128-bit state. The byte
  // substitution commutes with the permutation in both directions.
  auto bytes = operands.vectorType;
  SmallVector<int64_t, 64> indices;
  for (int64_t i = 0; i < bytes.getShape().front(); ++i) {
    int64_t row = i % 4;
    int64_t column = (i / 4 + (inverse ? 4 - row : row)) % 4;
    indices.push_back(i / 16 * 16 + 4 * column + row);
  }
  Value shifted =
      b.create<vector::Shuffle>(readOperand(0), b.constant(bytes, 0), indices);
  Value state =
      lookupBytes(b, shifted, packBytes(inverse ? inverseSBox : sBox));

  // AESDEC takes the transformed round key of the equivalent inverse
  // cipher. The key addition therefore follows InvMixColumns.
  if (!last)
    state = mixColumns(state, inverse);
  return writeOperand(0, b.bitXor(state, readOperand(1)));
}

//===----------------------------------------------------------------------===//
// Secure Hash Standard (FIPS 180-4)
//===----------------------------------------------------------------------===//

static Value rotateLeft(OpBuilder &b, Value x, unsigned amount) {
  return b.fshl(x, x, b.constant(x.getType(), amount));
}

Instruction *X86::Lifter::liftSHA1Schedule() {
  // SHA-1 places the earliest word at the high end of the XMM register.
  Value lhs = readOperand(0);
  Value rhs = readOperand(1);
  Value zero = b.constant(lhs.getType(), 0);
  switch (inst.getIClass()) {
  case XED_ICLASS_SHA1MSG1: {
    Value next =
        b.create<vector::Shuffle>(lhs, rhs, ArrayRef<int64_t>{6, 7, 0, 1});
    return writeOperand(0, b.bitXor(lhs, next));
  }
  case XED_ICLASS_SHA1MSG2: {
    // W19 depends on the newly computed W16. Rotate the first three
    // words together, then fold the missing contribution into lane zero.
    Value prior =
        b.create<vector::Shuffle>(rhs, zero, ArrayRef<int64_t>{4, 0, 1, 2});
    Value words = rotateLeft(b, b.bitXor(lhs, prior), 1);
    Value first =
        b.create<vector::Shuffle>(words, zero, ArrayRef<int64_t>{3, 4, 4, 4});
    return writeOperand(0, b.bitXor(words, rotateLeft(b, first, 1)));
  }
  case XED_ICLASS_SHA1NEXTE: {
    // After four rounds E is the original A rotated left by 30.
    Value a =
        b.create<vector::Shuffle>(lhs, zero, ArrayRef<int64_t>{4, 4, 4, 3});
    return writeOperand(0, b.add(rhs, rotateLeft(b, a, 30)));
  }
  default:
    llvm_unreachable("unexpected SHA-1 schedule operation");
  }
}

static Value rotateRight(OpBuilder &b, Value x, unsigned amount) {
  return b.fshr(x, x, b.constant(x.getType(), amount));
}

static Value xorThree(OpBuilder &b, Value x, Value y, Value z) {
  return b.bitXor(b.bitXor(x, y), z);
}

/// The two small sigma functions in the SHA-2 message schedule each use
/// two rotates and a logical shift. The counts depend on the word width.
static Value scheduleSigma(OpBuilder &b, Value words, bool first, bool wide) {
  struct Counts {
    unsigned rotate1, rotate2, shift;
  };
  constexpr Counts sha256[] = {{7, 18, 3}, {17, 19, 10}};
  constexpr Counts sha512[] = {{1, 8, 7}, {19, 61, 6}};
  auto [r1, r2, shift] = (wide ? sha512 : sha256)[first ? 0 : 1];
  return xorThree(b, rotateRight(b, words, r1), rotateRight(b, words, r2),
                  b.lshr(words, b.constant(words.getType(), shift)));
}

Instruction *X86::Lifter::liftSHA2Schedule(bool first) {
  auto type = operands.vectorType;
  bool wide = type.getElementType() == b.getI64Type();
  auto half = b.getVectorType({2}, type.getElementType());
  Value lhs = readOperand(0);
  Value rhs = readOperand(1, first && wide ? half : type);
  if (first) {
    // SHA-2 orders the schedule from low to high. The fourth lane
    // consumes the low word of the following block.
    Value next =
        b.create<vector::Shuffle>(lhs, rhs, ArrayRef<int64_t>{1, 2, 3, 4});
    return writeOperand(0, b.add(lhs, scheduleSigma(b, next, true, wide)));
  }

  // W18 and W19 use W16 and W17. Work on pairs to keep that dependency
  // explicit without four separate scalar message expressions.
  auto pair = [&](Value x, int64_t i) -> Value {
    return b.create<vector::Shuffle>(x, b.constant(type, 0),
                                     ArrayRef<int64_t>{i, i + 1});
  };
  Value low = b.add(pair(lhs, 0), scheduleSigma(b, pair(rhs, 2), false, wide));
  Value high = b.add(pair(lhs, 2), scheduleSigma(b, low, false, wide));
  return writeOperand(
      0, b.create<vector::Shuffle>(low, high, ArrayRef<int64_t>{0, 1, 2, 3}));
}

/// Keep the selected word in a one-lane vector for the round arithmetic.
static Value getWord(ImplicitLocOpBuilder &b, Value input, int64_t index) {
  return b.create<vector::Shuffle>(input, b.constant(input.getType(), 0),
                                   ArrayRef<int64_t>{index});
}

static Value packWords(ImplicitLocOpBuilder &b, Value low, Value second,
                       Value third, Value high) {
  auto pair = [&](Value x, Value y) -> Value {
    return b.create<vector::Shuffle>(x, y, ArrayRef<int64_t>{0, 1});
  };
  return b.create<vector::Shuffle>(pair(low, second), pair(third, high),
                                   ArrayRef<int64_t>{0, 1, 2, 3});
}

static Value choose(OpBuilder &b, Value x, Value y, Value z) {
  return b.bitXor(z, b.bitAnd(x, b.bitXor(y, z)));
}

static Value majority(OpBuilder &b, Value x, Value y, Value z) {
  return b.bitXor(b.bitAnd(x, b.bitXor(y, z)), b.bitAnd(y, z));
}

Instruction *X86::Lifter::liftSHA1Rounds() {
  // The immediate selects one of the four 20-round groups in FIPS 180-4.
  constexpr uint32_t constants[] = {0x5a827999, 0x6ed9eba1, 0x8f1bbcdc,
                                    0xca62c1d6};
  unsigned group = *operands.getControlByte() & 3;
  Value state = readOperand(0);
  Value message = readOperand(1);
  Value stateA = getWord(b, state, 3), stateB = getWord(b, state, 2);
  Value stateC = getWord(b, state, 1), stateD = getWord(b, state, 0);
  Value k = b.constant(stateA.getType(), constants[group]);
  Value stateE;
  for (int i = 3; i >= 0; --i) {
    // The first message word already includes E.
    Value w = getWord(b, message, i);
    if (stateE)
      w = b.add(w, stateE);
    Value f;
    if (group == 0)
      f = choose(b, stateB, stateC, stateD);
    else if (group == 2)
      f = majority(b, stateB, stateC, stateD);
    else
      f = xorThree(b, stateB, stateC, stateD);
    Value next = b.add(b.add(rotateLeft(b, stateA, 5), f), b.add(w, k));
    stateE = stateD;
    stateD = stateC;
    stateC = rotateLeft(b, stateB, 30);
    stateB = stateA;
    stateA = next;
  }
  return writeOperand(0, packWords(b, stateD, stateC, stateB, stateA));
}

namespace {
/// SHA-2 and SM3 split the compression state across the same two registers.
struct HashState {
  Value a, b, c, d, e, f, g, h;
};
} // namespace

static HashState unpackState(ImplicitLocOpBuilder &b, Value cdgh, Value abef) {
  return {getWord(b, abef, 3), getWord(b, abef, 2), getWord(b, cdgh, 3),
          getWord(b, cdgh, 2), getWord(b, abef, 1), getWord(b, abef, 0),
          getWord(b, cdgh, 1), getWord(b, cdgh, 0)};
}

/// SHA-2 compression uses three rotates in each of the capital sigmas.
static Value roundSigma(OpBuilder &b, Value x, unsigned r1, unsigned r2,
                        unsigned r3) {
  return xorThree(b, rotateRight(b, x, r1), rotateRight(b, x, r2),
                  rotateRight(b, x, r3));
}

Instruction *X86::Lifter::liftSHA2Rounds() {
  auto type = operands.vectorType;
  bool wide = type.getElementType() == b.getI64Type();
  Value cdgh = readOperand(0);
  Value abef = readOperand(1);
  Value wk = readOperand(2, b.getVectorType({2}, type.getElementType()));
  HashState s = unpackState(b, cdgh, abef);
  for (unsigned i = 0; i != 2; ++i) {
    Value s0 =
        wide ? roundSigma(b, s.a, 28, 34, 39) : roundSigma(b, s.a, 2, 13, 22);
    Value s1 =
        wide ? roundSigma(b, s.e, 14, 18, 41) : roundSigma(b, s.e, 6, 11, 25);
    Value ch = choose(b, s.e, s.f, s.g);
    Value maj = majority(b, s.a, s.b, s.c);
    Value t1 = b.add(b.add(s.h, getWord(b, wk, i)), b.add(s1, ch));
    Value t2 = b.add(s0, maj);
    s = {b.add(t1, t2), s.a, s.b, s.c, b.add(s.d, t1), s.e, s.f, s.g};
  }
  // The old ABEF register already holds the new CDGH.
  return writeOperand(0, packWords(b, s.f, s.e, s.b, s.a));
}

//===----------------------------------------------------------------------===//
// SM3
//===----------------------------------------------------------------------===//

static Value permuteSM3(OpBuilder &b, Value x, unsigned shift) {
  return xorThree(b, x, rotateLeft(b, x, shift), rotateLeft(b, x, shift + 8));
}

Instruction *X86::Lifter::liftSM3Schedule(bool first) {
  Value lhs = readOperand(0);
  Value rhs = readOperand(1);
  Value message = readOperand(2);
  Value zero = b.constant(lhs.getType(), 0);
  if (first) {
    // Defer W16's contribution to W19 until W16 is available.
    Value w13 =
        b.create<vector::Shuffle>(rhs, zero, ArrayRef<int64_t>{0, 1, 2, 4});
    Value tmp = xorThree(b, lhs, message, rotateLeft(b, w13, 15));
    return writeOperand(0, permuteSM3(b, tmp, 15));
  }
  Value words = xorThree(b, lhs, message, rotateLeft(b, rhs, 7));
  Value w16 =
      b.create<vector::Shuffle>(words, zero, ArrayRef<int64_t>{4, 4, 4, 0});
  // P1(ROL(W16, 15)) contributes rotations by 15, 30 and 6.
  Value carry = xorThree(b, rotateLeft(b, w16, 15), rotateLeft(b, w16, 30),
                         rotateLeft(b, w16, 6));
  return writeOperand(0, b.bitXor(words, carry));
}

Instruction *X86::Lifter::liftSM3Rounds() {
  // Start at an even round. No pair straddles the change of functions
  // and constants at round 16.
  unsigned round = *operands.getControlByte() & 0x3e;
  bool early = round < 16;
  uint32_t k = early ? 0x79cc4519 : 0x7a879d8a;
  HashState s = unpackState(b, readOperand(0), readOperand(1));
  Value message = readOperand(2);
  // CDGH arrives as the unrotated ABEF from two rounds earlier.
  s.c = rotateLeft(b, s.c, 9);
  s.d = rotateLeft(b, s.d, 9);
  s.g = rotateLeft(b, s.g, 19);
  s.h = rotateLeft(b, s.h, 19);
  for (unsigned i = 0; i != 2; ++i) {
    Value constant = b.constant(s.a.getType(), llvm::rotl(k, round + i));
    Value w = getWord(b, message, i);
    Value wPrime = b.bitXor(w, getWord(b, message, i + 2));
    Value a12 = rotateLeft(b, s.a, 12);
    Value ss1 = rotateLeft(b, b.add(b.add(a12, s.e), constant), 7);
    Value ss2 = b.bitXor(ss1, a12);
    Value ff = early ? xorThree(b, s.a, s.b, s.c) : majority(b, s.a, s.b, s.c);
    Value gg = early ? xorThree(b, s.e, s.f, s.g) : choose(b, s.e, s.f, s.g);
    Value t1 = b.add(b.add(ff, s.d), b.add(ss2, wPrime));
    Value t2 = b.add(b.add(gg, s.h), b.add(ss1, w));
    s = {t1,
         s.a,
         rotateLeft(b, s.b, 9),
         s.c,
         permuteSM3(b, t2, 9),
         s.e,
         rotateLeft(b, s.f, 19),
         s.g};
  }
  return writeOperand(0, packWords(b, s.f, s.e, s.b, s.a));
}

//===----------------------------------------------------------------------===//
// SM4
//===----------------------------------------------------------------------===//

/// SM4 surrounds inversion in GF(256) with the same affine transformation
/// on each side. Here x generates the field modulo x^8+x^7+x^6+x^5+x^4+x^2+1.
static constexpr auto sm4SBox = [] {
  constexpr auto inverses = getFieldInverses(
      [](unsigned x) { return (x << 1) ^ ((x & 0x80) ? 0x1f5 : 0); });
  auto affine = [](uint8_t x) -> uint8_t {
    return x ^ llvm::rotl(x, 1) ^ llvm::rotl(x, 3) ^ llvm::rotl(x, 6) ^
           llvm::rotl(x, 7) ^ 0xd3;
  };
  std::array<uint8_t, 256> table = {};
  for (unsigned i = 0; i != 256; ++i)
    table[i] = affine(inverses[affine(i)]);
  return table;
}();

/// Represent L and L' as binary matrices so each round consumes its
/// substitution once, independently of the number of rotations.
static APInt getSM4Matrix(bool keySchedule) {
  APInt matrix(32 * 32, 0);
  constexpr unsigned keyRotations[] = {0, 13, 23};
  constexpr unsigned dataRotations[] = {0, 2, 10, 18, 24};
  auto rotations =
      keySchedule ? ArrayRef(keyRotations) : ArrayRef(dataRotations);
  for (unsigned bit = 0; bit != 32; ++bit)
    for (unsigned shift : rotations)
      matrix.setBit(32 * ((bit + shift) % 32) + bit);
  return matrix;
}

Instruction *X86::Lifter::liftSM4Rounds(bool keySchedule) {
  // Process corresponding words of independent 128-bit blocks together.
  Value input = readOperand(0);
  Value keys = readOperand(1);
  unsigned blocks = operands.vectorType.getShape().front() / 4;
  auto bytes = b.getVectorType({4 * blocks}, b.getI8Type());
  auto words = b.getVectorType({blocks}, b.getI32Type());
  auto column = [&](Value data, unsigned i) -> Value {
    SmallVector<int64_t, 4> indices;
    for (unsigned j = 0; j != blocks; ++j)
      indices.push_back(4 * j + i);
    return b.create<vector::Shuffle>(data, b.constant(data.getType(), 0),
                                     indices);
  };

  APInt table = packBytes(sm4SBox);
  APInt matrix = getSM4Matrix(keySchedule);
  std::array<Value, 4> state;
  for (unsigned i = 0; i != 4; ++i)
    state[i] = column(input, i);
  for (unsigned i = 0; i != 4; ++i) {
    Value x =
        xorThree(b, state[(i + 1) % 4], state[(i + 2) % 4], state[(i + 3) % 4]);
    Value sum = b.bitXor(x, column(keys, i));
    Value sub = lookupBytes(b, b.bitcast(bytes, sum), table);
    Value transformed = b.bitcast(words, transformColumns(b, sub, matrix));
    state[i] = b.bitXor(state[i], transformed);
  }

  // Pack adjacent columns, then interleave the pairs in block order.
  auto interleave = [&](Value x, Value y, unsigned stride) -> Value {
    SmallVector<int64_t, 16> indices;
    for (unsigned i = 0; i != blocks; ++i)
      for (unsigned group : {i, i + blocks})
        for (unsigned j = 0; j != stride; ++j)
          indices.push_back(group * stride + j);
    return b.create<vector::Shuffle>(x, y, indices);
  };
  Value low = interleave(state[0], state[1], 1);
  Value high = interleave(state[2], state[3], 1);
  return writeOperand(0, interleave(low, high, 2));
}

/// Each 256-bit block holds one row-major binary matrix. Keeping the
/// block as the leading dimension prevents cross-products between halves
/// of a ZMM register. Dimension 2 is the common index of A[i,k] and B[k,j].
Instruction *X86::Lifter::liftBitMatrixProduct() {
  int64_t blocks = operands.vectorLength / 256;
  auto matrix = b.getVectorType({blocks, 16, 16}, b.getI1Type());
  auto left = b.getVectorType({blocks, 16, 16, 1}, b.getI1Type());
  auto right = b.getVectorType({blocks, 1, 16, 16}, b.getI1Type());
  auto shape = b.getVectorType({blocks, 16, 16, 16}, b.getI1Type());
  Value lhs = b.create<vector::Broadcast>(shape, readOperand(1, left));
  Value rhs = b.create<vector::Broadcast>(shape, readOperand(2, right));
  auto kind = inst.getIClass() == XED_ICLASS_VBMACOR16X16X16
                  ? vector::CombiningKind::OR
                  : vector::CombiningKind::XOR;
  Value result = b.create<vector::MultiDimReduction>(
      kind, b.bitAnd(lhs, rhs), readOperand(0, matrix), ArrayRef<int64_t>{2});
  return writeOperand(0, result);
}

/// VPMLDSABFLYDQ operates on signed 25-bit coefficients, two per
/// quadword. The immediate selects the input pairing, the twiddle factors
/// and whether the Montgomery multiplication precedes or follows the split.
Instruction *X86::Lifter::liftMLDSAButterfly() {
  int64_t n = operands.vectorLength / 64;
  auto full = b.getVectorType({2 * n}, b.getI32Type());
  auto words = b.getVectorType({n}, b.getI32Type());
  auto wide = b.getVectorType({n}, b.getI64Type());
  auto coeffs = b.getVectorType({n}, b.getIntegerType(25));
  unsigned imm = *operands.getControlByte();
  unsigned pairing = (imm >> 2) & 3;
  SmallVector<int64_t, 8> left, right, twiddle;
  SmallVector<int64_t, 16> interleave;
  for (int64_t j = 0; j < n; ++j) {
    // Pairing 2 picks (0, 2) and (1, 3) within each 128-bit lane.
    // Pairing 3 takes adjacent words of the second input.
    int64_t lane = (j / 2) * 4;
    int64_t i = pairing == 2 ? lane + j % 2 : 2 * j;
    left.push_back(i + (pairing == 1));
    right.push_back(i + (pairing == 2 ? 2 : pairing != 0));
    unsigned mode = imm & 3;
    twiddle.push_back(mode == 2 ? 2 * j : lane + (mode == 1 ? 2 : 0));
    interleave.append({j, j + n});
  }
  auto select = [&](Value source, ArrayRef<int64_t> mask) -> Value {
    Value selected =
        b.create<vector::Shuffle>(source, b.constant(full, 0), mask);
    return b.sext(words, b.trunc(coeffs, selected));
  };
  Value second = readOperand(1, full);
  Value x = select(pairing < 2 ? readOperand(0, full) : second, left);
  Value y = select(second, right);
  Value z = select(readOperand(2, full), twiddle);

  // Q = 2^23 - 2^13 + 1 and QInv = 1/Q modulo 2^32. The correction
  // uses the unsigned low word, even when the product is negative.
  auto montgomery = [&](Value v) -> Value {
    constexpr int64_t q = 8380417, qInv = 58728449;
    Value product = b.mul(b.sext(wide, v), b.sext(wide, z));
    Value low = b.mul(b.trunc(words, product), qInv);
    Value multiple = b.mul(b.zext(wide, low), q);
    Value high = b.ashr(b.sub(product, multiple), b.constant(wide, 32));
    return b.sext(words, b.trunc(coeffs, high));
  };
  bool inverse = imm & 16;
  if (!inverse)
    y = montgomery(y);
  Value sum = b.add(x, y);
  Value difference = b.sub(x, y);
  if (inverse)
    difference = montgomery(difference);

  // Fold bits above bit 22 using 2^23 = 8191 (mod Q). The resulting
  // signed representative need not be the least residue.
  Value pairs = b.create<vector::Shuffle>(sum, difference, interleave);
  Value low = b.bitAnd(pairs, b.constant(full, 0x7fffff));
  Value high = b.ashr(pairs, b.constant(full, 23));
  return writeOperand(0, b.add(low, b.mul(high, 8191)));
}

Instruction *X86::Lifter::liftLoadWrappingKey() {
  const X86 &arch = *inst.arch;
  Value control = readOperand(2);
  Value reserved = b.bitAnd(
      control, b.constant(b.getI32Type(), ~arch.getWrappingKeyControls()));
  Value valid = b.eq(reserved, b.constant(b.getI32Type(), 0));
  Value privileged = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
  return guardTransfer(b.bitAnd(privileged, valid), [&] {
    Value noBackup = b.trunc(b.getI1Type(), control);
    Value randomize =
        b.trunc(b.getI1Type(), b.lshr(control, b.constant(b.getI32Type(), 1)));
    // ModRM.reg holds the high half. XMM0 supplies the integrity key
    // independently, even when it is also one of the explicit inputs.
    Value encryption = join(readOperand(0), readOperand(1));
    Value failed = b.create<x86::InstallWrappingKey>(
        b.getI1Type(), readOperand(3), encryption, noBackup, randomize);
    b.store(arch.rflags, getFailureFlags(failed));
  });
}

Instruction *X86::Lifter::liftEncodeKey() {
  const X86 &arch = *inst.arch;
  auto block = b.getIntegerType(128);
  Value restrictions = readOperand(0);
  Value reserved = b.bitAnd(
      restrictions, b.constant(b.getI32Type(), ~arch.getKeyRestrictions()));
  return guardTransfer(b.eq(reserved, b.constant(b.getI32Type(), 0)), [&] {
    Value key = readOperand(1);
    Value metadata = b.zext(block, restrictions);
    bool wide = inst.getIClass() == XED_ICLASS_ENCODEKEY256;
    if (wide) {
      key = join(readOperand(2), key);
      metadata = b.bitOr(metadata, b.constant(block, 1 << 24));
    }
    auto wrapped = b.create<x86::WrapKey>(block, key.getType(),
                                          b.getIntegerType(5), key, metadata);
    // Write the clear metadata, integrity tag and ciphertext together.
    // The short form leaves XMM3 alone. Both clear XMM4 through XMM6.
    SmallVector<Value, 9> dests, values;
    for (auto dest : operands.outputs)
      dests.push_back(getStorage(dest));
    values.push_back(b.zext(b.getI32Type(), wrapped.getControls()));
    values.push_back(metadata);
    values.push_back(wrapped.getTag());
    Value ciphertext = wrapped.getCiphertext();
    if (wide) {
      values.push_back(b.trunc(block, ciphertext));
      Value high = b.lshr(ciphertext, b.constant(key.getType(), 128));
      values.push_back(b.trunc(block, high));
    } else {
      values.push_back(ciphertext);
    }
    values.append(3, b.constant(block, 0));
    dests.push_back(arch.rflags);
    values.push_back(mergeArithmeticFlags(b.constant(b.getI64Type(), 0)));
    b.parallelStore(dests, values);
  });
}

Instruction *X86::Lifter::liftHandleAES(bool decrypt) {
  // The memory operand precedes the implicit registers on the wide
  // forms and follows the explicit register on the single-block forms.
  unsigned count = operands.outputs.size();
  Value handle = readOperand(count == 1 ? 1 : 0);
  auto block = b.getIntegerType(128);
  Value metadata = b.trunc(block, handle);
  bool aes256 = cast<IntegerType>(handle.getType()).getWidth() == 512;

  // Check the reserved bits and key type in one comparison. A set
  // direction restriction disallows the corresponding transformation.
  unsigned permitted = inst.arch->getKeyRestrictions() & ~(decrypt ? 4u : 2u);
  Value mask = b.constant(b.getIntegerAttr(block, ~APInt(128, permitted)));
  Value expected = b.constant(block, aes256 ? 1 << 24 : 0);
  Value legal = b.eq(b.bitAnd(metadata, mask), expected);
  Value supervisor = b.eq(getPrivilegeLevel(), b.constant(b.getI2Type(), 0));
  Value unrestricted =
      b.eq(b.trunc(b.getI1Type(), metadata), b.constant(b.getI1Type(), 0));
  Value allowed = b.bitAnd(legal, b.bitOr(supervisor, unrestricted));

  SmallVector<Value, 8> destinations, inputs;
  for (auto dest : operands.outputs) {
    destinations.push_back(getStorage(dest));
    inputs.push_back(b.load(destinations.back()));
  }
  SmallVector<Type, 8> types(count, block);
  auto op = b.create<x86::CryptWithHandle>(
      b.getI1Type(), types, handle, allowed, inputs,
      decrypt ? b.getUnitAttr() : UnitAttr());
  Value accepted = b.eq(op.getRejected(), b.constant(b.getI1Type(), 0));
  return b.create<scf::If>(accepted, [&](OpBuilder &, Location) {
    if (count == 1)
      b.store(destinations.front(), op.getTransformed().front());
    else
      b.parallelStore(destinations, op.getTransformed());
  });
}
