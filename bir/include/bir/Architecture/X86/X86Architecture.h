//===- X86Architecture.h - X86 architecture ---------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_X86_X86ARCHITECTURE_H
#define BIR_ARCHITECTURE_X86_X86ARCHITECTURE_H

#include "bir/Architecture/X86/IL/X86.h"
#include "bir/IR/Architecture.h"
#include "bir/Interfaces/ControlFlowInterfaces.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"

namespace bir {
namespace x86 {
enum class Mode {
  Real16,
  Real32,
  Legacy16,
  Legacy32,
  Compat16,
  Compat32,
  Long64
};
/// Processor features that affect instruction decoding or execution.
struct Features {
  bool lzcnt = true;
  bool tzcnt = true;
  bool prefetchIT = true;
  bool movrs = true;
  bool cldemote = true;
  bool wbnoinvd = true;
  bool pause = true;
  /// CPUID may update IA32_BIOS_SIGN_ID on this processor.
  bool microcodeUpdate = true;
  /// Bytes per cache line, as reported by CPUID. A power of two.
  unsigned cacheLineBytes = 64;
  /// Interpret MPX opcodes as bounds operations when MPX is enabled.
  bool mpx = true;
  /// Additional linear address bits used for user MPX directory lookups.
  unsigned mawau = 0;
  /// Recognize the CET forms of the ENDBR and RDSSP NOP encodings.
  bool cet = true;
  /// Decode the indirect branch history fence in its reserved NOP slot.
  bool ibhf = true;
  /// CPUID.80000008H:EAX[7:0], including any memory encryption bit.
  unsigned physicalAddressBits = 52;
  /// Supported restriction and key-source bits from CPUID leaf 19H.
  unsigned keyRestrictions = 7;
  unsigned wrappingKeyControls = 3;
};
} // namespace x86

class X86 final : public Architecture {
public:
  X86(BIRContext *context, x86::Mode mode, x86::Features features = {});

  static void profile(llvm::FoldingSetNodeID &id, x86::Mode mode,
                      x86::Features features = {}) {
    id.AddInteger(static_cast<unsigned>(mode));
    id.AddBoolean(features.lzcnt);
    id.AddBoolean(features.tzcnt);
    id.AddBoolean(features.prefetchIT);
    id.AddBoolean(features.movrs);
    id.AddBoolean(features.cldemote);
    id.AddBoolean(features.wbnoinvd);
    id.AddBoolean(features.pause);
    id.AddBoolean(features.microcodeUpdate);
    id.AddInteger(features.cacheLineBytes);
    id.AddBoolean(features.mpx);
    id.AddInteger(features.mawau);
    id.AddBoolean(features.cet);
    id.AddBoolean(features.ibhf);
    id.AddInteger(features.physicalAddressBits);
    id.AddInteger(features.keyRestrictions);
    id.AddInteger(features.wrappingKeyControls);
  }
  x86::Mode getMode() const { return mode; }
  bool is64Bit() const { return mode == x86::Mode::Long64; }
  /// Compatibility mode uses the same system descriptors as 64-bit code.
  bool isIA32e() const {
    return is64Bit() || mode == x86::Mode::Compat16 ||
           mode == x86::Mode::Compat32;
  }
  bool isRealMode() const {
    return mode == x86::Mode::Real16 || mode == x86::Mode::Real32;
  }

  /// VEX encodings can address the low bank even on machines with EVEX.
  unsigned getNumVEXRegisters() const { return is64Bit() ? 16 : 8; }
  unsigned getCacheLineSize() const { return features.cacheLineBytes; }
  unsigned getKeyRestrictions() const { return features.keyRestrictions & 7; }
  unsigned getWrappingKeyControls() const {
    return features.wrappingKeyControls & 3;
  }
  unsigned getPhysicalAddressWidth() const {
    return features.physicalAddressBits;
  }
  unsigned getUserBoundsAddressWidth() const {
    return features.mawau < 16 ? 48 + features.mawau : 64;
  }

  /// Look up an input in this machine mode's assembly scope.
  Value lookupInput(StringRef name) override;

  Value getStackPointer() const { return stackPointer; }
  Value getFramePointer() const { return framePointer; }

  /// Type of a linear address after applying the segment base.
  IntegerType getLinearAddressType() const { return linearAddressType; }

  struct DecodedInstruction;

  /// Reaching flag writes for one straight-line instruction stream. A new
  /// stream starts with the architecture's incoming flags.
  class InstructionStream {
  public:
    explicit InstructionStream(const X86 &arch) : arch(arch) {}
    FailureOr<Instruction *> lift(const DecodedInstruction &inst,
                                  OpBuilder &builder);
    FailureOr<Value> getCondition(OpBuilder &builder,
                                  FlagConditionAttrInterface predicate);

  private:
    const X86 &arch;
    struct FlagState {
      // An absent writer denotes a live-in. A null writer kills the flag.
      std::optional<Instruction *> writer;
      SmallVector<Instruction *, 1> conditional;
    };
    llvm::SmallDenseMap<Attribute, FlagState, 8> writers;
    llvm::SmallDenseMap<Attribute, Value, 4> conditions;
  };

  /// Decode the first instruction and retain only the bytes it consumed.
  FailureOr<DecodedInstruction>
  decode(ArrayRef<uint8_t> bytes, uint64_t address, Attribute view = {}) const;

#define X86_VALUE(name, reg, width) Value name;
#include "bir/Architecture/X86/X86Values.def"

  /// Segment bases that contribute to addresses outside 64-bit mode.
  Value csbase, dsbase, esbase, ssbase;

  /// The set of extended state components currently in use.
  Value xinuse;
  /// User protection key rights, two bits for each of the 16 keys.
  Value pkru;
  /// Set during secure arbitration mode operation.
  Value seam;
  /// Set during the loader sub-mode of SEAM root operation.
  Value seam_loader;
  /// Interruptibility state after loading the stack segment.
  Value mov_ss_shadow;
  /// Set during execution inside an SGX enclave.
  Value enclave;
  /// Whether the processor is in system management mode.
  Value smm;
  /// Set during VMX operation, including periods with no current VMCS.
  Value vmx;
  /// Set while running a VMX guest.
  Value vmx_nonroot;
  /// Control word cached by the PadLock cipher engine while RFLAGS.K is set.
  Value padlock_cw;
  /// Current VMCS physical address, or all ones when none is current.
  Value vmcs;
  /// VMCB views of the complete segment state, aliasing the selector
  /// and hidden cache. Low to high, each view holds the selector,
  /// attributes, expanded limit and 64-bit base.
  Value fsState, gsState, ldtrState, trState;
  /// Set while executing in an RTM or HLE transaction.
  Value transactional;
  /// Cached local descriptor table entry. A null selector invalidates it.
  Value ldtDescriptor;
  /// Cached task state segment descriptor after acquiring the busy bit.
  Value taskDescriptor;
  /// Global interrupt flag used by AMD virtual machines.
  Value gif;

  /// Aliases of TOP and the four condition codes in the x87 status word.
  Value ftop, fc0, fc1, fc2, fc3;

  /// Logical views of the x87 data and tag words. Slot i names physical
  /// register (TOP + i) mod 8. A parallel store resolves every slot using
  /// the incoming TOP, even when it also moves the stack pointer.
  Value st[8], ftag[8];

  /// Physical AMX storage. TILECFG supplies the active rows and byte
  /// columns at run time, independently of the element interpretation.
  Value tmm[8];

  /// Writable MXCSR bits reported by the processor in an FXSAVE image.
  Value mxcsrMask;

private:
  class Lifter;
  struct Operands;

  x86::Mode mode;
  x86::Features features;
  IntegerType linearAddressType;
  Value stackPointer, framePointer;
};
} // namespace bir

MLIR_DECLARE_EXPLICIT_TYPE_ID(bir::X86)

#endif // BIR_ARCHITECTURE_X86_X86ARCHITECTURE_H
