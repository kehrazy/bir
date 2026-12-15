//===- X86Lift.h - X86 instruction lifter -----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_LIB_ARCHITECTURE_X86_X86LIFT_H
#define BIR_LIB_ARCHITECTURE_X86_X86LIFT_H

#include "X86Operands.h"
#include "bir/IR/Builders.h"

namespace bir {
class X86::Lifter {
public:
  Lifter(const DecodedInstruction &inst, OpBuilder &builder,
         InstructionStream &stream)
      : inst(inst), b(inst.loc, builder), stream(stream) {}

  FailureOr<Instruction *> lift();

private:
  Value getInitialScales();
  Instruction *liftBlockScales();
  Instruction *configureTiles(Value config);
  Instruction *liftTileConfig();
  Value clearTileStart(Value config);
  Value getTileIndex();
  Instruction *liftTileInsert(bool column);
  Instruction *liftTileExtract();
  Instruction *liftTileIntegerProduct(bool lhsSigned, bool rhsSigned,
                                      unsigned width = 8);
  Instruction *writeScaledTile(Value dot, int bias, bool allowE5M3);
  Instruction *
  liftTileMultiply(llvm::function_ref<Value(Value, Value, Value)> multiply);
  Instruction *liftTileHalfProduct(FloatType element);
  Instruction *liftTileOuterProduct(FloatType element);
  Instruction *liftTileFP8Product(FloatType lhs, FloatType rhs);
  Instruction *liftTileFP4Product();
  Instruction *liftTileZero();
  Value getTileField(Value config, unsigned byte, unsigned width);
  std::pair<Value, Value> getTileShape(Value config, Value tile);
  Instruction *liftTileTransfer();
  FailureOr<Instruction *> liftX87();
  Value readX87Operand(unsigned index);
  Instruction *liftX87Compare(bool quiet, bool writeFlags);
  Instruction *liftX87Trigonometric();
  Instruction *liftX87Decimal(bool store);
  Instruction *liftX87Remainder(bool nearest);
  Instruction *liftX87Environment(bool save, bool includeStack);
  Instruction *liftFXState(bool save, bool widePointers);
  Instruction *liftX87Constant(StringRef spelling, bool nearestIsUpper = true);
  Value getStorage(Operands::Storage storage);
  Value getInputStorage(unsigned index) {
    return getStorage(std::get<Operands::Storage>(operands.inputs[index]));
  }
  Value getCacheLineAddress();
  Instruction *writeEDXEAX(Value value, Value auxiliary = {});
  Instruction *liftMSR(bool write, bool user);
  Instruction *liftSEAMOps();
  void liftSEAMFunction(int64_t leaf);
  void transferTDState(bool save);
  void getSEAMDatabaseReference();
  void createSEAMReport(bool database);
  Instruction *guardSEAMRoot(llvm::function_ref<void()> body);
  Instruction *liftSEAMCall();
  Instruction *liftTDCall();
  Instruction *liftEnclaveSupervisor();
  void liftEnclaveSupervisorLeaf(int64_t leaf);
  void writeEnclaveFlags(ArrayRef<unsigned> carryCodes);
  Value getSGXFeature(unsigned bit);
  Instruction *liftEnclaveUser();
  void liftEnclaveUserLeaf(int64_t leaf);
  Instruction *guardEnclave(Value supported, unsigned cpl, uint32_t cr0Mask,
                            llvm::function_ref<void()> body);
  Value getSGXFeatures();
  void writeEnclaveStatus(Value status);
  Instruction *liftEnclaveVirtualization();
  Instruction *liftGetSec();
  void liftSecureFunction(int64_t leaf);
  Instruction *liftSecureInit();
  Instruction *liftPlatformConfig();
  void writePlatformStatus(Value code);
  Instruction *liftBindKey();
  Instruction *liftReverseMap();
  FailureOr<Instruction *> liftVMCB();
  Value physicalSlot(Type type, Value address);
  Instruction *liftVMXInvalidation();
  Instruction *liftVMCSPointer();
  Instruction *liftSendUserInterrupt();
  void postUserInterrupt(Value target, Value descriptor);
  Value loadMSR(uint32_t number);
  Instruction *liftEnqueue();
  Instruction *liftPageInvalidation();
  Value isCanonicalAddress(Value address);
  void invalidatePCID();
  Instruction *liftMSRList();
  Instruction *liftBoundMove();
  Instruction *liftBoundTable();
  Instruction *liftBoundCheck();
  Value convertBounds(Value bounds, bool toMemory);
  FailureOr<Instruction *> liftSavePrevSSP();
  Instruction *liftRestoreSSP();
  Instruction *liftShadowBusy(bool set);
  Value getShadowSlot(Type type, Value address);
  Value getShadowAddress();
  Value isShadowAligned(Value address);
  Instruction *liftShadowStore(bool user);
  Value isCETEnabled();
  Instruction *guardFeature(Value enabled, llvm::function_ref<void()> transfer);
  Instruction *liftIncSSP();
  Value getCETControl();
  Value isCETEnabled(Value control, uint64_t mask);
  Instruction *liftCETRead();
  Instruction *liftTimedWait();
  Instruction *liftMonitor();
  Instruction *liftSystemCall();
  Instruction *liftSystemDescriptor();
  Instruction *liftDescriptorQuery();
  Instruction *writeIfZeroFlag(Value condition, Value value);
  Instruction *liftAdjustPrivilege();
  Instruction *liftReturn();
  std::pair<Value, Value> readFarPointer();
  Instruction *liftFarTransfer();
  Instruction *liftSegmentTransfer();
  enum class SaveKind { Standard, Optimized, Compact, Supervisor };
  Value getEnabledComponents(bool supervisor);
  Value getStateAreaAddress();
  Value checkStateArea(Value base, bool supervisor);
  Instruction *liftSaveState(SaveKind kind, bool widePointers);
  Instruction *liftRestoreState(bool supervisor, bool widePointers);
  Instruction *guardTransfer(Value valid, llvm::function_ref<void()> transfer);
  Instruction *liftInterruptFlag(bool enable);
  Value getPrivilegeLevel();
  Value getIOPrivilegeLevel(Value flags);
  Instruction *liftPopFlags();
  Instruction *liftExtendedControl(bool write);
  Instruction *liftProtectionKeys(bool write);
  Instruction *liftMachineStatus();
  Value getRoundingMode();
  void setFlushToZeroEnvironment(Value result);
  void setFloatEnvironment(Value result);
  enum class RoundKind { Integral, Scaled, Reduce };
  Instruction *liftRound(RoundKind kind);
  enum class EstimateKind { Rcp, Rsqrt, Exp2 };
  Instruction *liftEstimate(EstimateKind kind, Attribute accuracy);
  Instruction *lift3DNowEstimate(bool squareRoot);
  Instruction *lift3DNowIteration(bool squareRoot);
  Value saturate3DNow(Value result);
  Instruction *writeFloatResult(Value result, Value previous = {});
  Value getStackSlot(Value offset);
  Value getFrameRegister();
  Instruction *liftEnter();
  void push(Value value);
  Instruction *liftPop(bool leave);
  Instruction *liftStackTransfer();
  Instruction *liftPortTransfer(bool input);
  enum class StringKind { Transfer, Compare, RepeatEqual, RepeatNotEqual };
  Instruction *liftString(StringKind kind);
  Instruction *liftMultiply();
  Value join(Value high, Value low);
  Instruction *liftCompareExchange(bool pair);
  FailureOr<Instruction *> liftConditionalCompare(bool test);
  Value mergeArithmeticFlags(Value bits);
  Value getFailureFlags(Value failed);
  Instruction *writeCarry(Value carry);
  Value getLowDigitAdjust(Value input, FlagWriteAttrInterface flags = {});
  FailureOr<Instruction *> liftCompareAdd(FlagConditionAttrInterface predicate);
  Instruction *liftDivide(bool isSigned);
  Value getMask();
  Value getPassThru(Value dest);
  Value readVector(Value source, VectorType type);
  Value mergeUpperLanes(Value value, Type destType);
  Value getVectorWriteback(Value dest, Value value, Value previous);
  Value readOperand(unsigned index, VectorType type = {});
  enum class Conversion {
    Signed,
    Unsigned,
    TruncSigned,
    TruncUnsigned,
    SatSigned,
    SatUnsigned,
    SatTruncSigned,
    SatTruncUnsigned
  };
  Value convert(Value input, Type result, Conversion kind);
  Instruction *liftScalarToInteger(FloatType from, Conversion kind);
  Instruction *liftIntegerToScalar(FloatType to, Conversion kind);
  Instruction *liftScalarConversion(FloatType from, FloatType to);
  enum class HalfSelection { Broadcast, Even, Odd };
  Instruction *liftWidenHalf(FloatType from, HalfSelection selection);
  Instruction *liftNarrowHalf(FloatType to, bool pair);
  Value readNarrowingInput(FloatType from, Type to, bool pair);
  Instruction *liftNarrowFloat(bool saturate, bool roundToOdd = false);
  Instruction *liftBiasedFP4();
  Instruction *liftBiasedFP8(bool saturate);
  Instruction *liftInt4(bool isSigned);
  Instruction *liftHalfDotProduct(FloatType element);
  Instruction *liftComplexMultiply(bool accumulate, bool conjugate);
  Instruction *liftPackedConversion(Type from, Type to,
                                    Conversion kind = Conversion::Signed,
                                    unsigned lanes = 0);
  enum class FMAKind { Add, Sub, NegAdd, NegSub, AddSub, SubAdd };
  Value negate(Value value);
  Value selectFromPairs(Value value, bool odd);
  std::pair<Value, Value> splitPairs(Value value);
  Instruction *liftWideningReduction(unsigned from, unsigned to, bool isSigned,
                                     bool subtract);
  Instruction *liftMultiplyAdd(bool bytes);
  enum class MACLanes { All, Even, Odd, Pairs };
  Instruction *liftMultiplyAccumulate(unsigned width, MACLanes lanes,
                                      bool saturate);
  Value clampSigned(Value value, unsigned width, bool symmetric = false);
  Instruction *liftFloatDotProduct(FloatType element);
  enum class SADKind { Packed, Multiple, DoubleBlock };
  Instruction *liftSumAbsoluteDifferences(SADKind kind);
  Instruction *liftDotProduct(unsigned width, bool lhsSigned, bool rhsSigned,
                              bool saturate);
  Instruction *liftFourDotProduct(bool saturate);
  Value accumulateDotProduct(Value acc, Value lhs, Value rhs, unsigned width,
                             bool lhsSigned, bool rhsSigned, bool saturate);
  Value negateAlternating(Value value, bool even);
  Instruction *liftHorizontal(bool subtract, bool saturate = false);
  Instruction *liftFMA(FMAKind kind, unsigned x, unsigned y, unsigned z);
  Value loadFourElements();
  Value splatElement(Value tuple, unsigned index);
  Instruction *liftFourFMA(bool subtract);
  Instruction *liftGroupBroadcast(unsigned width, unsigned count);
  Instruction *liftPermuteHalves();
  Instruction *liftBroadcast(unsigned sourceWidth = 0);
  Instruction *liftMultiplyAdd52(bool high);
  Instruction *liftHighMultiply(bool isSigned, unsigned roundBits = 0);
  Instruction *liftEvenMultiply(bool isSigned);
  Instruction *liftCarrylessMultiply();
  Instruction *liftGFMultiply();
  Instruction *liftGFAffine(bool inverse);
  Instruction *liftAESKeyGenAssist();
  Value mixColumns(Value input, bool inverse);
  Instruction *liftAESRound(bool inverse, bool last);
  Value readQWordPerByte(unsigned index, VectorType bytes);
  Instruction *liftSHA1Schedule();
  Instruction *liftSHA2Schedule(bool first);
  Instruction *liftSHA1Rounds();
  Instruction *liftSHA2Rounds();
  Instruction *liftSM3Schedule(bool first);
  Instruction *liftSM3Rounds();
  Instruction *liftSM4Rounds(bool keySchedule);
  Instruction *liftBitMatrixProduct();
  Instruction *liftMLDSAButterfly();
  Instruction *liftLoadWrappingKey();
  Instruction *liftEncodeKey();
  Instruction *liftHandleAES(bool decrypt);
  Value getPadLockAddress(Value base);
  Instruction *liftPadLockRandom();
  Value isPadLockEnabled();
  Instruction *liftMontgomeryMultiply();
  Value isPadLockAligned(Value address);
  Instruction *liftPadLockHash(unsigned width);
  Value getPadLockControlBit(unsigned bit);
  enum class CipherMode { ECB, CBC, CFB, CTR, OFB };
  Instruction *liftPadLockCipher(CipherMode mode);
  void liftPadLockBlock(CipherMode mode, Value source, Value dest, Value iv);
  Instruction *liftCRC32();
  std::pair<Value, Value> broadcastRowsAndColumns(Value lhs, Value rhs);
  Instruction *liftConflict();
  Instruction *liftIntersect();
  Instruction *liftSaturating(bool isSigned, bool subtract) {
    return writeSaturated(readOperand(0), readOperand(1), isSigned, subtract);
  }
  Instruction *writeSaturated(Value lhs, Value rhs, bool isSigned,
                              bool subtract);
  enum class NarrowKind { Truncate, Signed, Unsigned, Symmetric };
  Instruction *liftPack(unsigned width, bool isSigned);
  Instruction *liftNarrow(unsigned from, unsigned to, NarrowKind kind);
  Instruction *liftExtension(bool isSigned, unsigned sourceWidth);
  Instruction *writeComparison(Value predicate);
  Instruction *writeMask(Value predicate);
  Instruction *liftVectorTest(unsigned signWidth);
  Instruction *liftFloatCompare(unsigned predicate);
  Instruction *liftFloatClass();
  Value testFloatClass(Value input, llvm::FPClassTest test);
  Instruction *liftGetExponent();
  Value getUnbiasedExponent(Value input, Value exponent);
  Instruction *liftGetMantissa();
  Instruction *liftFixup();
  Value getFixupResponses(Value previous, Value input);
  Instruction *liftScale();
  Value scaleByPowerOfTwo(Value input, Value power);
  Value propagateNaN(Value input, Value result);
  Value prepareCompareOperand(Value value);
  Instruction *liftRange(bool minMax);
  Instruction *liftScalarCompare(FloatType type, bool quiet, bool enhanced);
  Instruction *liftPackedCompare(bool isSigned, bool xop = false);
  Instruction *liftPackedStringCompare();
  Value getStringValidity(Value data, Value length);
  Value compareStrings(Value lhs, Value rhs, Value validLhs, Value validRhs,
                       unsigned control);
  Instruction *liftTernaryLogic();
  Instruction *liftMove(Attribute hint = {});
  Instruction *liftMaskMove(unsigned maskIndex);
  Instruction *liftCompact(bool expand);
  Instruction *liftIndexedMemory(bool gather);
  std::pair<Value, Value> getIndexedAddress();
  std::pair<Value, Value> getIndexedAddress(Value indices);
  enum class PrefetchKind { Read, Write, Instruction, ReadShared };
  Instruction *liftPrefetch(PrefetchKind kind, unsigned locality);
  Instruction *liftInsert(unsigned width, unsigned count = 1);
  Instruction *liftExtract(unsigned width, unsigned count = 1);
  Instruction *liftInsertPS();
  Instruction *liftHalfMove(bool high);
  Instruction *liftDuplicate(unsigned index);
  Instruction *liftLowMove(unsigned width);
  Instruction *liftBranch(Value condition);
  Instruction *trapIf(Value condition, uint8_t vector);
  FailureOr<Instruction *> liftLoop(FlagConditionAttrInterface predicate = {});
  FailureOr<Instruction *>
  liftConditionalFaultingMove(FlagConditionAttrInterface predicate);
  FailureOr<Instruction *>
  liftConditional(FlagConditionAttrInterface predicate);
  Instruction *liftByteShift(bool left);
  Instruction *liftAlign(bool bytes);
  Instruction *liftPermute(unsigned index);
  Instruction *liftLaneShuffle(unsigned groupSize, bool twoTables = false);
  Instruction *liftShuffle(unsigned groupSize, unsigned start = 0);
  Value readShiftCount();
  Instruction *liftSignedShift(bool arithmetic);
  Value readScalarShiftCount(IntegerType type, unsigned index);
  Value getMaskedCount(unsigned index, Type type, unsigned width);
  Instruction *liftBitTest();
  Instruction *liftBitExtract();
  Instruction *liftQuadwordField(bool insert);
  Instruction *liftParallelBits(bool deposit);
  Instruction *liftTrailingBits();
  Instruction *liftFunnelShift(bool left, bool rotate);
  Instruction *liftUnpack(bool high, unsigned groupBits = 128);
  Instruction *liftUnpackBytes();
  Instruction *liftBlockShuffle();
  Instruction *liftBlend();
  Instruction *writeOperand(unsigned index, Value value, Value previous = {});

  const DecodedInstruction &inst;
  ImplicitLocOpBuilder b;
  InstructionStream &stream;
  Operands operands;
  Value maskBits, mask;
  Value upperBits;
};
} // namespace bir

#endif // BIR_LIB_ARCHITECTURE_X86_X86LIFT_H
