//===- X86.td - X86 instructions ---------------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ARCHITECTURE_X86_IL_X86_TD
#define BIR_ARCHITECTURE_X86_IL_X86_TD

include "bir/IR/BuiltinTypes.td"
include "bir/IR/OpBase.td"
include "bir/Interfaces/ControlFlowInterfaces.td"
include "bir/Interfaces/FlagInterfaces.td"
include "bir/Interfaces/SideEffectInterfaces.td"

def X86 : Dialect {
  let name = "x86";
  let cppNamespace = "::bir::x86";
}

class X86_Op<string mnemonic, list<Trait> traits = []>
    : Op<X86, mnemonic, !listconcat([DefaultFallThrough], traits)>;

//===----------------------------------------------------------------------===//
// Memory access hints
//===----------------------------------------------------------------------===//

def X86_Locked : AttrDef<X86, "Locked"> {
  let mnemonic = "locked";
  let summary = "A locked memory read-modify-write";
  let description = [{
    The operation's read and write of the destination form one indivisible
    access. On a conditional exchange this includes the initial comparison
    and the writeback on either path.
    The access orders earlier and later loads and stores. Memory exchanges
    have this ordering even in the absence of an explicit LOCK prefix.
  }];
}

def X86_InterruptShadow : AttrDef<X86, "InterruptShadow"> {
  let mnemonic = "interrupt_shadow";
  let summary = "Delay interrupt recognition when enabling IF";
  let description = [{
    When the store changes IF from zero to one, maskable interrupts remain
    inhibited at this instruction boundary. Executing the next instruction
    or delivering an intervening event ends the inhibition.
  }];
}

def X86_AfterLoads : AttrDef<X86, "AfterLoads"> {
  let mnemonic = "after_loads";
  let summary = "Wait for preceding instructions and loads before sampling";
  let description = [{
    The time stamp and auxiliary ID are sampled after preceding instructions
    have executed and preceding loads are globally visible. Preceding stores
    need not be globally visible, and later instructions may begin early.
  }];
}

def X86_RemoteAtomic : AttrDef<X86, "RemoteAtomic"> {
  let mnemonic = "remote_atomic";
  let summary = "A weakly ordered atomic update eligible for remote execution";
}

def X86_DirectStore : AttrDef<X86, "DirectStore"> {
  let mnemonic = "direct_store";
  let summary = "Write directly using the write-combining protocol";
  let description = [{
    Direct stores bypass the cache hierarchy. A 64-byte direct store
    requires a 64-byte aligned destination and writes the entire line
    atomically. This guarantee does not extend to the source load.
  }];
}

def X86_NonTemporal : AttrDef<X86, "NonTemporal"> {
  let mnemonic = "nontemporal";
  let summary = "Access data with a non-temporal locality hint";
}

def X86_ReadShared : AttrDef<X86, "ReadShared"> {
  let mnemonic = "read_shared";
  let summary = "Request a shared cache line on a read";
}

//===----------------------------------------------------------------------===//
// Floating-point environment
//===----------------------------------------------------------------------===//

def X86_SSEEstimate : AttrDef<X86, "SSEEstimate"> {
  let mnemonic = "sse_estimate";
  let summary = "SSE reciprocal or reciprocal square root estimate";
  let description = [{
    The relative error of a normal result is at most 1.5 times 2^-12.
    Subnormal inputs and outputs are treated as signed zeros. No SIMD
    floating-point exceptions are reported.
  }];
}

def X86_AMDEstimate : AttrDef<X86, "AMDEstimate"> {
  let mnemonic = "amd_estimate";
  let summary = "3DNow reciprocal and reciprocal square root estimates";
  let description = [{
    PFRCP supplies 14 bits of significand precision and PFRSQRT supplies
    15. The low input element supplies both outputs. A signed zero gives
    the largest normal value with the same sign.
  }];
}

def X86_Estimate14 : AttrDef<X86, "Estimate14"> {
  let mnemonic = "estimate14";
  let summary = "AVX-512 reciprocal or reciprocal square root estimate";
  let description = [{
    For normal results the maximum relative error is below 2^-14, with
    an additional rounding error bound of 2^-11 for FP16 or 2^-8 for BF16.
    FP32 and FP64 honor MXCSR denormal controls. FP16 retains subnormals.
  }];
}

def X86_Estimate28 : AttrDef<X86, "Estimate28"> {
  let mnemonic = "estimate28";
  let summary = "AVX-512ER reciprocal or reciprocal square root estimate";
  let description = [{
    The relative error is below 2^-28 before final rounding to the
    destination format. Exception suppression is controlled separately.
  }];
}

def X86_Estimate23 : AttrDef<X86, "Estimate23"> {
  let mnemonic = "estimate23";
  let summary = "AVX-512ER base-two exponential with relative error below 2^-23";
}

def X86_FCWPrecision : AttrDef<X86, "FCWPrecision"> {
  let mnemonic = "fcw";
  let summary = "Round an extended result to the precision selected by FCW";
  let description = [{
    FCW bits 9:8 select 24 (00), 53 (10) or 64 (11) significant bits.
    The operation rounds once, using its rounding direction operand.
    The exponent range remains that of f80 at all three precisions.
  }];
}

def X86_PreserveSign : AttrDef<X86, "PreserveSign"> {
  let mnemonic = "preserve_sign";
  let summary = "Flush subnormal inputs and outputs to signed zero";
  let description = [{
    Use LLVM's preserve-sign denormal mode on both sides of the operation.
    Inactive lanes taken from a pass-through value retain their original
    bits. The mode applies independently of the current MXCSR settings.
  }];
}

//===----------------------------------------------------------------------===//
// Status flags and conditions
//===----------------------------------------------------------------------===//

class X86_Flag<string name> : AttrDef<X86, name> {
  let mnemonic = !tolower(name);
}

// Reserved bits have no identity. IOPL starts at bit 12 and spans two bits.
defvar RFlags = ["CF", "", "PF", "", "AF", "", "ZF", "SF", "TF", "IF", "DF",
                 "OF", "IOPL", "", "NT", "", "RF", "VM", "AC", "VIF", "VIP", "ID"];
foreach i = 0...21 in {
  defvar flag = RFlags[i];
  if !ne(flag, "") then
    def X86_#flag : X86_Flag<flag> {
      let extraClassDeclaration = [{
        static constexpr unsigned getBitPosition() { return }] # i # [{; }
      }];
    }
}
defvar X87Flags = ["FC0", "FC1", "FC2", "FC3"];
foreach flag = X87Flags in
  def X86_#flag : X86_Flag<flag>;
defvar X86Flags = !listconcat(!filter(f, RFlags, !ne(f, "")), X87Flags);

class X86_FloatCompareFlags<string name, string mnemonic>
    : FlagWriteAttr<X86, name, mnemonic,
                    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF]>;

def X86_CompareFlags : X86_FloatCompareFlags<"CompareFlags", "comi"> {
  let summary = "COMI flags for a scalar floating-point comparison";
  let description = [{
    Unordered inputs set CF, PF and ZF. Ordered comparisons set CF for
    less than and ZF for equality. OF, SF and AF are cleared.
  }];
}

def X86_EnhancedCompareFlags
    : X86_FloatCompareFlags<"EnhancedCompareFlags", "comx"> {
  let summary = "AVX10.2 scalar comparison flags";
  let description = [{
    ZF reports ordered equality. SF includes unordered inputs as well.
    OF is clear only for greater than. CF and PF follow COMI.
  }];
}

def X86_ZeroBit : FlagWriteAttr<X86, "ZeroBit", "zero_bit", [X86_ZF]> {
  let summary = "Take ZF from bit six of the new RFLAGS value";
}

def X86_CarryBit : FlagWriteAttr<X86, "CarryBit", "carry_bit", [X86_CF]> {
  let summary = "Take CF from bit zero of the new RFLAGS value";
}

def X86_ComplementCarry : FlagWriteAttr<X86, "ComplementCarry",
    "complement_carry", [X86_CF], [], [X86_CF]> {
  let summary = "Complement CF and preserve all other flags";
}

def X86_ASCIIAdjust : FlagWriteAttr<X86, "ASCIIAdjust", "ascii_adjust",
    [X86_CF, X86_AF], [X86_PF, X86_ZF, X86_SF, X86_OF], [X86_AF]> {
  let summary = "Set CF and AF together when an ASCII digit needs correction";
}

def X86_DecimalAdjust : FlagWriteAttr<X86, "DecimalAdjust", "decimal_adjust",
    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF], [X86_OF], [X86_CF, X86_AF]> {
  let summary = "Flags from adding or subtracting a packed decimal correction";
  let description = [{
    Bit 1 of the correction byte records the low digit adjustment, and
    bit 5 records the high digit adjustment. DAS also sets CF on a borrow
    from the low correction. The corrected byte determines SF, ZF and PF.
  }];
}

def X86_StatusBits : FlagWriteAttr<X86, "StatusBits", "status_bits",
                                  [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF]> {
  let summary = "Restore the five arithmetic flags in the low byte of RFLAGS";
}

def X86_ArithmeticBits : FlagWriteAttr<X86, "ArithmeticBits", "arithmetic_bits",
    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF]> {
  let summary = "Restore the six arithmetic flags from their RFLAGS positions";
}

defvar PoppedFlags = [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_TF,
                      X86_IF, X86_DF, X86_OF, X86_IOPL, X86_NT, X86_RF];

def X86_PopFlags16 : FlagWriteAttr<X86, "PopFlags16", "pop_flags16",
    PoppedFlags, [], [X86_IF, X86_IOPL]> {
  let summary = "Restore a 16-bit flags image and clear RF";
}

def X86_PopFlags : FlagWriteAttr<X86, "PopFlags", "pop_flags",
    !listconcat(PoppedFlags, [X86_AC, X86_ID]), [], [X86_IF, X86_IOPL]> {
  let summary = "Restore a 32-bit or 64-bit flags image and clear RF";
}

def X86_BitTestFlags : FlagWriteAttr<X86, "BitTestFlags", "bit_test_flags",
    [X86_CF], [X86_PF, X86_AF, X86_SF, X86_OF]> {
  let summary = "Copy the selected bit of a bit string into carry";
  let description = [{
    The producer combines the original word and a single-bit mask. Carry
    records their intersection before any update. ZF is preserved.
  }];
}

def X86_MaskTestFlags : FlagWriteAttr<X86, "MaskTestFlags", "mask_test_flags",
    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF]> {
  let summary = "Flags from testing the intersection or union of two masks";
  let description = [{
    ZF reports an empty result. For intersection, CF reports that the first
    mask contains all bits of the second. For union, CF reports a full mask.
    The other arithmetic flags are cleared.
  }];
}

def X86_Flags : AttrDef<X86, "Flags", [
    DeclareAttrInterfaceMethods<FlagWriteAttrInterface,
        ["getReadFlags", "getUndefinedFlags", "isConditional", "getFlagName"]>]> {
  let mnemonic = "flags";
  let summary = "Flag effects of one decoded X86 instruction";
  let parameters = (ins
      ArrayRefParameter<"::bir::Attribute">:$readFlags,
      ArrayRefParameter<"::bir::Attribute">:$writtenFlags,
      ArrayRefParameter<"::bir::Attribute">:$undefinedFlags,
      "bool":$conditional);
  let hasCustomAssemblyFormat = 1;
  let extraClassDeclaration = [{
    static ::bir::Attribute lookupFlag(::bir::BIRContext *ctx, ::llvm::StringRef name);
    static unsigned getRFlagsBit(::bir::Attribute flag);
  }];
  let extraClassDefinition = [{
    ::bir::Attribute $cppClass::lookupFlag(::bir::BIRContext *ctx, ::llvm::StringRef name) {
    }] # !interleave(!foreach(f, X86Flags,
        "  if (name == " # f # "Attr::getMnemonic()) return " # f # "Attr::get(ctx);"), "\n") # [{
      return {};
    }

    unsigned $cppClass::getRFlagsBit(::bir::Attribute flag) {
    }] # !interleave(!foreach(f, !filter(s, RFlags, !ne(s, "")),
        "  if (::llvm::isa<" # f # "Attr>(flag)) return " # f # "Attr::getBitPosition();"), "\n") # [{
      llvm_unreachable("expected an RFLAGS flag");
    }

    ::llvm::StringRef $cppClass::getFlagName(::bir::Attribute flag) const {
    }] # !interleave(!foreach(f, X86Flags,
        "  if (::llvm::isa<" # f # "Attr>(flag)) return " # f # "Attr::getMnemonic();"), "\n") # [{
      return {};
    }
  }];
}

class X86_Condition<string name, string cc, list<AttrDef> reads>
    : AttrDef<X86, name, [FlagConditionAttrInterface]> {
  let mnemonic = cc;
  let extraClassDeclaration = [{
    ::bir::FlagWriteAttrInterface getFlagEffects() const;
  }];
  let extraClassDefinition = [{
    ::bir::FlagWriteAttrInterface $cppClass::getFlagEffects() const {
      return FlagsAttr::get(getContext(), { }] #
          !interleave(!foreach(flag, reads, flag.cppType # "::get(getContext())"), ", ") #
          [{ }, {}, {}, false);
    }
  }];
}

def X86_AuxiliaryCarry : X86_Condition<"AuxiliaryCarry", "auxiliary_carry", [X86_AF]>;
def X86_Overflow : X86_Condition<"Overflow", "o", [X86_OF]>;
def X86_NoOverflow : X86_Condition<"NoOverflow", "no", [X86_OF]>;
def X86_Below : X86_Condition<"Below", "b", [X86_CF]>;
def X86_AboveEqual : X86_Condition<"AboveEqual", "ae", [X86_CF]>;
def X86_Equal : X86_Condition<"Equal", "e", [X86_ZF]>;
def X86_NotEqual : X86_Condition<"NotEqual", "ne", [X86_ZF]>;
def X86_BelowEqual : X86_Condition<"BelowEqual", "be", [X86_CF, X86_ZF]>;
def X86_Above : X86_Condition<"Above", "a", [X86_CF, X86_ZF]>;
def X86_Sign : X86_Condition<"Sign", "s", [X86_SF]>;
def X86_NoSign : X86_Condition<"NoSign", "ns", [X86_SF]>;
def X86_Parity : X86_Condition<"Parity", "p", [X86_PF]>;
def X86_NoParity : X86_Condition<"NoParity", "np", [X86_PF]>;
def X86_Less : X86_Condition<"Less", "l", [X86_SF, X86_OF]>;
def X86_GreaterEqual : X86_Condition<"GreaterEqual", "ge", [X86_SF, X86_OF]>;
def X86_LessEqual : X86_Condition<"LessEqual", "le", [X86_ZF, X86_SF, X86_OF]>;
def X86_Greater : X86_Condition<"Greater", "g", [X86_ZF, X86_SF, X86_OF]>;

//===----------------------------------------------------------------------===//
// System instructions
//===----------------------------------------------------------------------===//

// As with MLIR's MPI barrier, conservatively order accesses to the
// default resource. A fence does not name a particular memory operand.
class X86_Barrier<string name> : X86_Op<name, [MemoryEffects<[MemRead, MemWrite]>]> {
  let assemblyFormat = "attr-dict";
}

def X86_LFence : X86_Barrier<"lfence"> {
  let summary = "Wait for earlier loads and local instruction completion";
  let description = [{
    Later instructions wait until the fence completes. Earlier stores
    may still be buffered.
  }];
}

def X86_SFence : X86_Barrier<"sfence"> {
  let summary = "Order earlier stores before later stores";
  let description = [{
    Earlier stores must become globally visible before later stores.
    Loads can pass the fence in either direction.
  }];
}

def X86_MFence : X86_Barrier<"mfence"> {
  let summary = "Order earlier loads and stores before later memory accesses";
  let description = [{
    All preceding loads and stores become globally visible before any
    subsequent load or store. The fence does not serialize instruction fetch.
  }];
}

def X86_IBHF : X86_Op<"ibhf", [NoMemoryEffect]> {
  let summary = "Fence indirect branch history";
  let description = [{
    When the supervisor branch history control is active, earlier branch
    history cannot influence later indirect branch target predictions
    in that predictor mode. Data accesses remain unordered.
  }];
  let assemblyFormat = "attr-dict";
}

def X86_Serialize : X86_Barrier<"serialize"> {
  let summary = "Serialize instruction execution";
  let description = [{
    Complete preceding instructions, drain buffered writes and finish
    changes to processor state before fetching the next instruction.
  }];
}

def X86_MCommit : X86_Barrier<"mcommit"> {
  let summary = "Wait for outstanding persistent stores and check for errors";
  let description = [{
    Complete pending commits to persistent memory on the issuing processor
    and report outstanding write errors. Dirty cache lines still require
    explicit writeback.
  }];
}

def X86_Pause : X86_Op<"pause", [NoMemoryEffect]> {
  let summary = "Hint that the processor is executing a spin loop";
  let description = [{
    Execution can be delayed for an implementation-defined interval.
    The hint preserves register values and imposes no memory ordering.
  }];
  let assemblyFormat = "attr-dict";
}

class X86_CacheLineOp<string name, list<MemoryEffect> effects>
    : X86_Op<name, [PredOpTrait<"expected a reference to i8",
       SubstLeaves<"$_self", "::bir::getElementTypeOrSelf($address.getType())",
                   Bits<8>.predicate>>]> {
  let arguments = (ins Arg<BIR_Ref, "a byte in the selected line", effects>:$address);
  let assemblyFormat = "`(` $address `)` attr-dict";
}

def X86_CLFlush : X86_CacheLineOp<"clflush", [MemRead, MemWrite]> {
  let summary = "Write back and invalidate a cache line";
  let description = [{
    Write back modified data before invalidating the line throughout
    the coherence domain. Flushes are ordered with each other and writes.
  }];
}

def X86_CLFlushOpt : X86_CacheLineOp<"clflushopt", [MemRead, MemWrite]> {
  let summary = "Write back and invalidate a cache line with relaxed ordering";
  let description = [{
    A flush can overlap writebacks and other flushes to different lines.
    A store fence orders these requests.
  }];
}

def X86_CLWB : X86_CacheLineOp<"clwb", [MemRead, MemWrite]> {
  let summary = "Write back a modified cache line";
  let description = [{
    The processor may retain a clean copy. As with CLFLUSHOPT, a store
    fence orders outstanding requests.
  }];
}

def X86_CLDemote : X86_CacheLineOp<"cldemote", [MemRead]> {
  let summary = "Hint that a line can move away from the core";
  let description = [{
    The processor may move the line to a more distant cache or ignore
    the hint. The request does not guarantee a writeback.
  }];
}

def X86_INVD : X86_Barrier<"invd"> {
  let summary = "Invalidate internal caches without writing back dirty lines";
  let description = [{
    Modified data in invalidated lines can be lost. The operation also
    signals external caches to invalidate their contents.
  }];
}

def X86_WBINVD : X86_Barrier<"wbinvd"> {
  let summary = "Write back modified cache lines and invalidate caches";
  let description = [{
    Write back modified data before invalidating internal caches and
    signaling external caches to write back and invalidate their lines.
  }];
}

def X86_WBNOINVD : X86_Barrier<"wbnoinvd"> {
  let summary = "Write back modified cache lines without requiring invalidation";
  let description = [{
    Complete a cache-wide writeback. Clean copies may remain cached.
  }];
}

// The processor enumerates state component sizes and offsets through
// CPUID leaf 0xD. The masks and XSAVE header remain ordinary BIR values.
class X86_ComponentOp<string name> : X86_Op<name, [
    PredOpTrait<"expected a byte reference to the save area",
      SubstLeaves<"$_self", "::bir::getElementTypeOrSelf($base.getType())",
                  Bits<8>.predicate>>]>;

def X86_SaveComponents : X86_ComponentOp<"save_components"> {
  let summary = "Write selected processor state components to a save area";
  let description = [{
    The selected bits specify the payloads to write. A zero layout uses
    the CPU's standard offsets. With bit 63 set, pack the components in
    layout order, applying their individual alignment requirements even
    when a write is omitted. Leave the header and software area untouched.
    The modified optimization allows the processor to omit unchanged
    components when saving back to the area from which it restored them.
    Standard-format MXCSR and its mask are transferred separately.
    Wide pointers select the 64-bit FIP and FDP fields in the x87 payload.
  }];
  let arguments = (ins Arg<BIR_Ref, "save area", [MemWrite]>:$base,
                       Bits<64>:$selected, Bits<64>:$layout,
                       BIR_UnitAttr:$modified, BIR_UnitAttr:$widePointers);
  let assemblyFormat = [{
    `(` $base `,` $selected `,` $layout `)` (`modified` $modified^)?
    (`wide` $widePointers^)? attr-dict
  }];
  let hasVerifier = 1;
}

def X86_RestoreComponents : X86_ComponentOp<"restore_components"> {
  let summary = "Load or initialize selected processor state components";
  let description = [{
    Load components in the first mask using the layout from XCOMP_BV.
    Reset components in the second mask to their architectural initial
    values. Preserve all remaining components. The two masks are disjoint.
    In standard format, requesting either SSE or AVX also restores MXCSR
    from the legacy area. Reject reserved MXCSR bits before installation.
    Wide pointers select the 64-bit FIP and FDP fields in the x87 payload.
    Update the processor's in-use and modified tracking for this area.
  }];
  let arguments = (ins Arg<BIR_Ref, "save area", [MemRead]>:$base,
                       Bits<64>:$loaded, Bits<64>:$initialized, Bits<64>:$layout,
                       BIR_UnitAttr:$widePointers);
  let assemblyFormat = [{
    `(` $base `,` $loaded `,` $initialized `,` $layout `)`
    (`wide` $widePointers^)? attr-dict
  }];
  let hasVerifier = 1;
}

def X86_ResolveSegment : X86_Op<"resolve_segment",
    [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Check a protected-mode segment selector and resolve its base";
  let description = [{
    Read the descriptor from the GDT or current LDT and check the table
    limit, type, privilege and presence before making either result
    available. A successful lookup may set the descriptor's accessed bit.
    Return the selector to install with its cached attributes and the
    32-bit base field. A null data selector invalidates the segment.
    Stack loads require writable data, RPL and DPL equal to CPL, and
    enforce the mode-specific rules for null SS. Failure raises the
    corresponding segment fault before the destination update.
  }];
  let arguments = (ins Bits<16>:$selector, Bits<2>:$privilege,
                       BIR_UnitAttr:$stack, BIR_UnitAttr:$longMode);
  let results = (outs Bits<16>:$checked, Bits<32>:$base);
  let assemblyFormat = [{
    `(` $selector `,` $privilege `)` (`stack` $stack^)?
    (`long` $longMode^)? attr-dict
  }];
}

def X86_StackShadow : AttrDef<X86, "StackShadow"> {
  let mnemonic = "stack_shadow";
  let summary = "Inhibit interrupts and debug traps after loading SS";
  let description = [{
    A successful SS load inhibits interrupt delivery and certain debug
    exceptions until the next instruction completes or another event is
    delivered.
  }];
}

def X86_QueryDescriptor : X86_Op<"query_descriptor", [MemoryEffects<[MemRead]>]> {
  let summary = "Query a protected-mode descriptor without loading a segment";
  let description = [{
    Read the GDT or LDT entry selected by the index and TI bit. The second
    result is false for null selectors, invalid tables, out-of-bounds entries
    and descriptors hidden by CPL or RPL. Conforming code bypasses the
    privilege test. IA-32e system entries use the extended table bounds.

    The first result holds the low 64 bits of a visible descriptor, or zero
    on failure. The caller tests its type. The query ignores the present bit
    and leaves the accessed bit unchanged.
  }];
  let arguments = (ins Bits<16>:$selector, Bits<2>:$privilege, BIR_UnitAttr:$ia32e);
  let results = (outs Bits<64>:$descriptor, Bits<1>:$visible);
  let assemblyFormat = [{
    `(` $selector `,` $privilege `)` (`ia32e` $ia32e^)? attr-dict
  }];
}

def X86_TableRegister : Type<Or<[Bits<48>.predicate, Bits<80>.predicate]>,
    "descriptor table limit and 32- or 64-bit base", "::bir::IntegerType">;

class X86_SystemDescriptor<string name, list<Trait> traits> : X86_Op<name, traits> {
  let arguments = (ins X86_TableRegister:$table, Bits<16>:$selector);
  let results = (outs Bits<128>:$descriptor);
  let assemblyFormat = "`(` $table `,` $selector `)` attr-dict";
}

def X86_ResolveLDT : X86_SystemDescriptor<"resolve_ldt",
                                         [MemoryEffects<[MemRead]>]> {
  let summary = "Resolve an LDT selector in the global descriptor table";
  let description = [{
    A null selector returns an invalid (zero) descriptor without reading
    memory. Otherwise check the global index, descriptor type, presence
    and base. A 32-bit table base selects an eight-byte descriptor, zero
    extended in the result. A 64-bit base selects a sixteen-byte entry.
    Invalid entries fault before the local descriptor table changes.
  }];
}

def X86_AcquireTask : X86_SystemDescriptor<"acquire_task",
                                         [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Mark an available task state segment busy and cache its descriptor";
  let description = [{
    Require a non-null global selector for an available, present TSS.
    Check the full eight- or sixteen-byte entry selected by the table
    format and set its busy bit with a locked read-modify-write. Return
    the updated descriptor, zero extended for legacy tables. A failed
    check faults before any update. Execution stays in the current task.
  }];
}

def X86_Syscall : AttrDef<X86, "Syscall"> {
  let mnemonic = "syscall";
  let summary = "Enter the system service selected by STAR, LSTAR or CSTAR";
  let description = [{
    Save the continuation in (E)CX. In IA-32e mode also save the flags
    in R11 and mask the live flags with FMASK. Load the code and stack
    selectors from STAR without changing the stack pointer.
  }];
}

def X86_Sysenter : AttrDef<X86, "Sysenter"> {
  let mnemonic = "sysenter";
  let summary = "Enter a system service with a new stack";
  let description = [{
    Select the kernel segments using IA32_SYSENTER_CS and switch stacks
    using IA32_SYSENTER_ESP. The caller supplies its own continuation.
  }];
}

class X86_FastReturn<string name> : AttrDef<X86, name, [
    PredAttrTrait<"return width is 32 or 64 bits",
      CPred<"$width == 32 || $width == 64">>]> {
  let parameters = (ins "unsigned":$width);
  let assemblyFormat = "`<` $width `>`";
}

def X86_Sysret : X86_FastReturn<"Sysret"> {
  let mnemonic = "sysret";
  let summary = "Resume the system call continuation in (E)CX";
  let description = [{
    Select the user segments using STAR. In IA-32e mode restore flags
    from R11. A 32-bit return uses ECX and enters compatibility mode
    when returning from 64-bit code.
  }];
}

def X86_Sysexit : X86_FastReturn<"Sysexit"> {
  let mnemonic = "sysexit";
  let summary = "Resume execution at (E)DX with the user stack in (E)CX";
  let description = [{
    Select the user segments relative to IA32_SYSENTER_CS. The return
    width selects the register pair and the destination execution mode.
  }];
}

def X86_SupervisorEventReturn : AttrDef<X86, "SupervisorEventReturn"> {
  let mnemonic = "erets";
  let summary = "Return to the interrupted supervisor context";
  let description = [{
    Restore the supervisor continuation from the FRED event frame.
    Resume at the saved stack level without changing privilege.
  }];
}

def X86_UserEventReturn : AttrDef<X86, "UserEventReturn"> {
  let mnemonic = "eretu";
  let summary = "Return to user code from a FRED event handler";
  let description = [{
    Restore the user continuation and stack from the FRED event frame.
    Restore user execution state and switch the active GS base.
  }];
}

def X86_ResumeFromSMM : AttrDef<X86, "ResumeFromSMM"> {
  let mnemonic = "rsm";
  let summary = "Return from system management mode";
  let description = [{
    Resume at the saved instruction pointer using the processor state
    in the SMRAM save area. The interrupted stack holds no return frame.
  }];
}

def X86_Address : Type<Or<[Bits<32>.predicate, Bits<64>.predicate]>,
                       "32- or 64-bit integer", "::bir::IntegerType">;

class X86_TransactionOp<string name> : X86_Op<name, [
    DeclareOpInterfaceMethods<ControlFlowInterface>,
    MemoryEffects<[MemRead, MemWrite]>]> {
  let assemblyFormat = "attr-dict";
}

def X86_BeginTransaction : X86_TransactionOp<"begin_transaction"> {
  let summary = "Start a transaction with a fallback continuation";
  let description = [{
    Checkpoint registers and start speculative memory accesses at the
    outermost begin. On abort, roll back to that checkpoint, place the
    abort status in EAX and transfer to the saved fallback. A nested
    begin increases nesting depth without replacing the outer fallback.
  }];
  let arguments = (ins X86_Address:$fallback);
  let assemblyFormat = "$fallback attr-dict";
}

def X86_AbortTransaction : X86_TransactionOp<"abort_transaction"> {
  let summary = "Abort the outermost transaction if one is active";
  let description = [{
    Restore the checkpoint and resume at the outermost fallback with
    bit zero of EAX set and the reason in bits 31:24. Outside RTM this
    instruction falls through without changing state.
  }];
  let arguments = (ins Bits<8>:$reason);
  let assemblyFormat = "$reason attr-dict";
}

def X86_EndTransaction : X86_TransactionOp<"end_transaction"> {
  let summary = "Finish a transaction and publish the outermost writes";
  let description = [{
    Decrease nesting depth. At depth zero, commit the speculative writes
    atomically or roll back to the saved fallback on failure. Ending a
    transaction while tracking is suspended aborts it. Executing outside
    a transaction raises a general protection fault.
  }];
}

def X86_SuspendTracking : X86_TransactionOp<"suspend_tracking"> {
  let summary = "Suspend transactional load address tracking";
  let description = [{
    Stop adding subsequent loads to the transaction's read set. Abort
    the current transaction if tracking was already suspended. Outside
    RTM the instruction has no effect.
  }];
}

def X86_ResumeTracking : X86_TransactionOp<"resume_tracking"> {
  let summary = "Resume transactional load address tracking";
  let description = [{
    Add subsequent loads to the transaction's read set again. Abort
    the current transaction if tracking was already active. Outside
    RTM the instruction has no effect.
  }];
}

def X86_Halt : X86_Op<"halt", [NoMemoryEffect,
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Suspend the current logical processor";
  let description = [{
    Stop executing instructions until a wake event occurs. When an
    interrupt wakes the processor the saved instruction pointer names
    the instruction following the halt.
  }];
  let assemblyFormat = "attr-dict";
}

def X86_Monitor : X86_Op<"monitor", [MemoryEffects<[MemRead]>]> {
  let summary = "Arm the processor's store monitor";
  let description = [{
    Watch the implementation-defined range containing the linear address.
    A store to that range can end a subsequent wait. The extended form
    arms the MONITORX facility used by MWAITX. ECX supplies extensions
    and EDX supplies hints. No data value is loaded into a register.
  }];
  let arguments = (ins X86_Address:$address, Bits<32>:$extensions,
                       Bits<32>:$hints, BIR_UnitAttr:$extended);
  let assemblyFormat = [{
    $address `,` $extensions `,` $hints (`extended` $extended^)? attr-dict
  }];
}

def X86_UserMonitor : X86_Op<"umonitor", [MemoryEffects<[MemRead]>]> {
  let summary = "Arm the user-mode store monitor for UMWAIT";
  let description = [{
    Monitor the range containing the given linear address and wake a
    waiting logical processor on a matching store. This monitor pairs
    with UMWAIT independently of the privileged MONITOR facility.
  }];
  let arguments = (ins X86_Address:$address);
  let assemblyFormat = "$address attr-dict";
}

def X86_MonitorWait : X86_Op<"mwait", [MemoryEffects<[MemRead]>]> {
  let summary = "Wait for a store or an event that ends the wait";
  let description = [{
    If the matching monitor is still armed, request the idle state in
    the hints operand. Bit zero of extensions enables wakeup on masked
    interrupts. The optional timeout selects MWAITX. Its value counts
    clock ticks when bit one of extensions enables the timer.
  }];
  let arguments = (ins Bits<32>:$hints, Bits<32>:$extensions,
                       Optional<Bits<32>>:$timeout);
  let assemblyFormat = [{
    $hints `,` $extensions (`timeout` $timeout^)? attr-dict
  }];
}

def X86_TimedWait : X86_Op<"timed_wait", [MemoryEffects<[MemRead]>]> {
  let summary = "Wait until a TSC deadline or an earlier wake event";
  let description = [{
    The state bit requests C0.1 when set and C0.2 otherwise. The
    monitored form also wakes when a store disarms the user monitor.
    IA32_UMWAIT_CONTROL can restrict the requested state and cap the
    duration. Return true only if this earlier OS deadline expires.
  }];
  let arguments = (ins Bits<1>:$state, Bits<64>:$deadline, BIR_UnitAttr:$monitored);
  let results = (outs Bits<1>:$expired);
  let assemblyFormat = [{
    `(` $state `,` $deadline `)` (`monitored` $monitored^)? `:` type($expired) attr-dict
  }];
}

def X86_ResetHistory : X86_Op<"reset_history", [NoMemoryEffect]> {
  let summary = "Reset the requested components of processor history";
  let description = [{
    Reset each selected history component on the current logical
    processor. The mask comes from EAX. Software can only request
    components enabled by IA32_HRESET_ENABLE.
  }];
  let arguments = (ins Bits<32>:$mask);
  let assemblyFormat = "$mask attr-dict";
}

def X86_TraceWrite : X86_Op<"trace_write", [MemoryEffects<[MemWrite]>]> {
  let summary = "Submit a doubleword or quadword to Processor Trace";
  let description = [{
    Evaluate the payload even when tracing is disabled. The processor
    emits a PTW packet of the payload width when its trace configuration
    permits it. The write effect accounts for the trace output buffer.
  }];
  let arguments = (ins X86_Address:$payload);
  let assemblyFormat = "$payload attr-dict";
}

def X86_ShadowStack : AttrDef<X86, "ShadowStack"> {
  let mnemonic = "shadow_stack";
  let summary = "Access a shadow stack at the current privilege level";
  let description = [{
    The addressed page must admit a shadow-stack access. A load can
    fault even when its value is discarded, as on INCSSP.
  }];
}

def X86_UserShadowStack : AttrDef<X86, "UserShadowStack"> {
  let mnemonic = "user_shadow_stack";
  let summary = "Write a shadow stack with user access rights";
  let description = [{
    The processor performs the write with user-mode permissions even
    though only supervisor code can request it through WRUSS.
  }];
}

def X86_InvalidatePage : X86_Barrier<"invalidate_page"> {
  let summary = "Invalidate local translations of a linear address";
  let description = [{
    The address selects a page without reading its contents. Invalidate
    translations for the current context, including global mappings.
    An explicit ASID selects the corresponding SVM address space instead.
  }];
  let arguments = (ins X86_Address:$address, Optional<Bits<32>>:$asid);
  let assemblyFormat = "$address (`asid` $asid^)? attr-dict";
}

def X86_BroadcastInvalidation : X86_Barrier<"broadcast_invalidation"> {
  let summary = "Issue a broadcast TLB invalidation";
  let description = [{
    The low bits of page select the address, PCID and ASID filters and
    control inclusion of global translations. The context packs the ASID
    below the PCID. The low 16 bits of range count additional pages, and
    bit 31 selects the 2 MiB stride. A subsequent TLBSYNC waits for
    completion on other processors.
  }];
  let arguments = (ins X86_Address:$page, Bits<32>:$contextID, Bits<32>:$range);
  let assemblyFormat = "$page `,` $contextID `,` $range attr-dict";
}

def X86_TLBSync : X86_Barrier<"tlbsync"> {
  let summary = "Wait for outstanding broadcast TLB invalidations";
  let description = [{
    The issuing processor waits for completion of its earlier INVLPGB
    requests. With enhanced invalidation enabled, bit zero also requests
    completion of the corresponding IOMMU invalidations.
  }];
  let arguments = (ins X86_Address:$control);
  let assemblyFormat = "$control attr-dict";
}

def X86_InvalidatePCID : X86_Barrier<"invalidate_pcid"> {
  let summary = "Invalidate translations by process context";
  let description = [{
    Scope zero names an address within one PCID. Scope one names the
    entire context. Scopes two and three select all contexts. Only
    scope two requires invalidation of global translations.
  }];
  let arguments = (ins Bits<2>:$scope, Bits<12>:$pcid, Bits<64>:$address);
  let assemblyFormat = "$scope `,` $pcid `,` $address attr-dict";
}

def X86_Enqueue : X86_Op<"enqueue", [
    PredOpTrait<"expected a reference to i512",
      SubstLeaves<"$_self", "::bir::getElementTypeOrSelf($port.getType())",
                  Bits<512>.predicate>>]> {
  let summary = "Attempt an atomic command write to a device queue";
  let description = [{
    The command contains a valid process identifier and privilege bit.
    Acceptance transfers all 64 bytes to the device and returns false.
    A full queue or a destination that cannot accept enqueue stores
    returns true without committing a write.
  }];
  let arguments = (ins Arg<BIR_Ref, "enqueue register", [MemWrite]>:$port,
                       Bits<512>:$command);
  let results = (outs Bits<1>:$retry);
  let assemblyFormat = "`(` $port `,` $command `)` `:` type($retry) attr-dict";
}

def X86_SupervisorAccess : AttrDef<X86, "SupervisorAccess"> {
  let mnemonic = "supervisor";
  let summary = "Check access rights at supervisor privilege regardless of CPL";
}

def X86_NotifyProcessor : X86_Barrier<"notify_processor"> {
  let summary = "Deliver a notification interrupt to a physical APIC ID";
  let description = [{
    A posted interrupt needs a notification only when no earlier
    notification is outstanding and suppression is disabled. Delivery
    follows publication of the pending vector in the shared descriptor.
  }];
  let arguments = (ins Bits<32>:$destination, Bits<8>:$vector);
  let assemblyFormat = "$destination `,` $vector attr-dict";
}

def X86_ConfigureProfile : X86_Barrier<"configure_profile"> {
  let summary = "Switch the active lightweight profiling control block";
  let description = [{
    Flush outstanding records and counters to the old block and stop
    profiling. A zero offset leaves it stopped. Otherwise validate the
    block and its ring buffer relative to DS, mask requested events
    against LWP_CFG and start counting from the updated block. The
    processor retains linear addresses across subsequent DS changes.
  }];
  let arguments = (ins X86_Address:$offset, Bits<64>:$segmentBase);
  let assemblyFormat = "$offset `,` $segmentBase attr-dict";
}

def X86_FlushProfile : X86_Op<"flush_profile", [
    MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Publish profiling state and return the active block offset";
  let description = [{
    Finish pending records and update the producer offset and counters
    in the active control block. Return its offset relative to the given
    DS base, or zero when profiling is disabled. Counting continues.
  }];
  let arguments = (ins Bits<64>:$segmentBase);
  let results = (outs X86_Address:$offset);
  let assemblyFormat = "`(` $segmentBase `)` `:` type($offset) attr-dict";
}

class X86_ProfileEvent<string name> : X86_Op<name, [
    MemoryEffects<[MemRead, MemWrite]>]> {
  let arguments = (ins Bits<16>:$tag, Bits<32>:$data, Bits<64>:$address,
                       Bits<64>:$value);
  let assemblyFormat = "`(` $tag `,` $data `,` $address `,` $value `)` attr-dict";
}

def X86_InsertProfileEvent : X86_ProfileEvent<"insert_profile_event"> {
  let summary = "Append a software event to the lightweight profiling buffer";
  let description = [{
    While profiling is active, record event 255 with the executing
    processor's core ID and optional timestamp. Return true when a full
    synchronized buffer prevents the producer offset from advancing.
    Continuous mode wraps instead. Disabled profiling returns false.
  }];
  let results = (outs Bits<1>:$full);
  let assemblyFormat = [{
    `(` $tag `,` $data `,` $address `,` $value `)` `:` type($full) attr-dict
  }];
}

def X86_SampleProfileValue : X86_ProfileEvent<"sample_profile_value"> {
  let summary = "Count a programmed value sample";
  let description = [{
    If event 1 is enabled, decrement its counter. On underflow append
    a record containing the tag, data, instruction address and value,
    then reload the programmed interval. Buffer overflow updates the
    missed-event count without changing flags.
  }];
}

def X86_VMXStatus : FlagWriteAttr<X86, "VMXStatus", "vmx_status",
    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF]> {
  let summary = "Produce arithmetic flags from the VMX completion status";
  let description = [{
    The first result encodes VMsucceed (0), VMfailInvalid (1) or
    VMfailValid (2). The invalid form sets CF. The valid form sets ZF
    and records the error in the current VMCS. Other arithmetic flags
    are clear. A fault or a VM exit does not return a status.
  }];
}

class X86_VMXOp<string name, list<Trait> traits = []> : X86_Op<name,
    !listconcat([MemoryEffects<[MemRead, MemWrite]>, FlagsInterface], traits)> {
  let results = (outs Bits<2>:$status);
  let extraClassDeclaration = [{
    ::bir::FlagWriteAttrInterface getFlagsAttr() {
      return VMXStatusAttr::get(getContext());
    }
  }];
}

// The current pointer survives failure. An invalid pointer is represented
// by all ones, including outside 64-bit mode.
class X86_VMCSOp<string name> : X86_VMXOp<name> {
  let arguments = (ins Bits<64>:$current, Bits<64>:$physical);
  let results = (outs Bits<2>:$status, Bits<64>:$next);
  let assemblyFormat = "`(` $current `,` $physical `)` attr-dict";
}

def X86_EnterVMX : X86_VMCSOp<"enter_vmx"> {
  let summary = "Enter VMX root operation using the VMXON region";
  let description = [{
    Verify the region's physical address, alignment and revision ID.
    On entry install the VMXON pointer, invalidate the current VMCS
    pointer and block INIT. Re-entry in root operation fails.
  }];
}

def X86_LeaveVMX : X86_VMXOp<"leave_vmx"> {
  let summary = "Leave VMX operation and release VMX resources";
  let description = [{
    On success invalidate the current pointer and unblock INIT outside
    SMM. VMXOFF under dual-monitor treatment of SMIs and SMM fails.
  }];
  let arguments = (ins Bits<64>:$current);
  let results = (outs Bits<2>:$status, Bits<64>:$next);
  let assemblyFormat = "`(` $current `)` attr-dict";
}

def X86_LoadVMCS : X86_VMCSOp<"load_vmcs"> {
  let summary = "Make a VMCS current on this logical processor";
  let description = [{
    Validate the physical page and revision ID, rejecting the VMXON
    region. On success make this VMCS active and return its address.
    Other active structures retain their launch state.
  }];
}

def X86_ClearVMCS : X86_VMCSOp<"clear_vmcs"> {
  let summary = "Flush a VMCS and reset its launch state";
  let description = [{
    Reject an invalid physical address and the VMXON region. Commit
    cached state to the selected page, mark it inactive and clear its
    launch state. Invalidate the current pointer only on a match.
  }];
}

def X86_ReadVMCS : X86_VMXOp<"read_vmcs", [
    AllTypesMatch<["field", "value"]>]> {
  let summary = "Read a VMCS component at the current operand width";
  let description = [{
    A field encoding can select the upper half of a 64-bit component.
    In non-root operation the VMREAD bitmap controls access to the
    shadow VMCS through the link pointer. A failed read yields a status
    only. Consumers must guard the destination write on success.
  }];
  let arguments = (ins Bits<64>:$current, X86_Address:$field);
  let results = (outs Bits<2>:$status, X86_Address:$value);
  let assemblyFormat = "`(` $current `,` $field `)` `:` type($value) attr-dict";
}

def X86_VMCSInput : Type<Or<[X86_Address.predicate, BIR_Ref.predicate]>,
                         "32- or 64-bit integer or memory reference", "::bir::Type">;

def X86_WriteVMCS : X86_VMXOp<"write_vmcs", [
    TypesMatchWith<"field and source widths must match",
                   "source", "field", "::bir::getElementTypeOrSelf($_self)">]> {
  let summary = "Update a VMCS component selected by its field encoding";
  let description = [{
    Resolve the current or shadow VMCS before accessing a memory source.
    The memory read precedes validation of the field and its write
    permissions. An invalid pointer or unsupported component leaves
    the target field unchanged.
  }];
  let arguments = (ins Bits<64>:$current, X86_Address:$field,
                       X86_VMCSInput:$source);
  let assemblyFormat = "`(` $current `,` $field `,` $source `)` attr-dict";
}

class X86_VMXInvalidation<string name> : X86_VMXOp<name, [
    PredOpTrait<"expected a reference to a 128-bit descriptor",
      SubstLeaves<"$_self", "::bir::getElementTypeOrSelf($descriptor.getType())",
                  Bits<128>.predicate>>]> {
  // A disabled scope reports VMfail before reading the descriptor.
  let arguments = (ins Bits<64>:$current, Bits<2>:$scope, Bits<1>:$enabled,
                       BIR_Ref:$descriptor);
  let assemblyFormat = [{
    `(` $current `,` $scope `,` $enabled `,` $descriptor `)` attr-dict
  }];
}

def X86_InvalidateEPT : X86_VMXInvalidation<"invalidate_ept"> {
  let summary = "Invalidate translations derived from extended page tables";
  let description = [{
    Scope one validates the EPT pointer in the descriptor's low qword
    and invalidates mappings associated with its page frame. Scope two
    invalidates mappings for all EPT pointers. An unsupported scope or
    invalid pointer reports VMfail without invalidating translations.
  }];
}

def X86_InvalidateVPID : X86_VMXInvalidation<"invalidate_vpid"> {
  let summary = "Invalidate translations tagged with a virtual processor ID";
  let description = [{
    Bits 63:16 of the descriptor must be clear. Scope two invalidates
    all nonzero VPIDs. Other scopes require a nonzero low word. Scope
    zero selects one canonical address from the high qword. Scopes one
    and three select one VPID, with scope three retaining global entries.
    Invalid descriptors and unsupported scopes report VMfail.
  }];
}

def X86_EnterGuest : X86_VMXOp<"enter_guest", [
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Launch or resume the guest selected by the current VMCS";
  let description = [{
    A launch requires a clear VMCS. A resume requires a launched VMCS.
    Check VM-entry controls and host state before loading guest state.
    Successful entry sets the launch state and transfers control to the
    guest RIP. Only the failure path falls through with VMX status.
  }];
  let arguments = (ins Bits<64>:$current, BIR_UnitAttr:$resume);
  let assemblyFormat = "`(` $current `)` (`resume` $resume^)? attr-dict";
}

def X86_CallMonitor : X86_VMXOp<"call_monitor", [
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Request service from the virtual machine monitor";
  let description = [{
    Guest execution exits to the host with the VMCALL exit reason.
    The host supplies the calling convention. In root operation request
    dual-monitor SMM treatment using the current VMCS. Only a failed
    root request falls through with a VMX failure status.
  }];
  let arguments = (ins Bits<64>:$current);
  let assemblyFormat = "`(` $current `)` attr-dict";
}

def X86_SwitchEPT : X86_Op<"switch_ept", [
    MemoryEffects<[MemRead, MemWrite]>,
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Switch the active extended page table in VMX non-root operation";
  let description = [{
    A disabled VM function or out-of-range index exits to the monitor
    before looking up an EPT pointer. Otherwise read the indexed qword
    from the VMCS's EPTP list. Exit if the pointer is invalid. Success
    installs the new EPTP and updates the EPTP index when enabled,
    preserving arithmetic flags.
  }];
  let arguments = (ins Bits<64>:$current, Bits<9>:$index, Bits<1>:$eligible);
  let assemblyFormat = "`(` $current `,` $index `,` $eligible `)` attr-dict";
}

def X86_Physical : AttrDef<X86, "Physical"> {
  let mnemonic = "physical";
  let summary = "Access a physical address without linear page translation";
  let description = [{
    A physical reference bypasses the current address space. In a guest,
    nested translation can still apply to guest physical addresses.
  }];
}

def X86_ByteRef : Type<And<[BIR_Ref.predicate, SubstLeaves<"$_self",
    "::bir::getElementTypeOrSelf($_self)", Bits<8>.predicate>]>,
    "reference to a byte", "::bir::RefType">;

def X86_RunGuest : X86_Op<"run_guest", [
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Run a guest using an SVM control block and host save area";
  let description = [{
    Save the host state and continuation, validate the guest state and
    enter the guest with GIF set. On an intercepted event write the
    exit information and guest state to the VMCB, restore the host,
    clear GIF and continue after VMRUN. Invalid guest state produces an
    immediate invalid-state exit. VMLOAD and VMSAVE handle the remaining
    segment and system-call state separately.
  }];
  let arguments = (ins
      Arg<X86_ByteRef, "VMCB", [MemRead, MemWrite]>:$guest,
      Arg<X86_ByteRef, "host state", [MemRead, MemWrite]>:$host,
      X86_Address:$continuation);
  let assemblyFormat = "$guest `,` $host `return_to` $continuation attr-dict";
}

def X86_SVMCall : X86_Op<"svm_call", [
    DeclareOpInterfaceMethods<ControlFlowInterface>,
    MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Request an SVM hypervisor service";
  let description = [{
    An intercepted VMMCALL exits to the host. Without an intercept the
    instruction raises #UD. The prefixed guest-exit form uses the guest
    hypervisor communication block protocol under encrypted state
    virtualization. The MSR operand carries either a block address or
    an inline protocol request.
  }];
  let arguments = (ins Optional<Bits<64>>:$ghcb);
  let assemblyFormat = "(`ghcb` $ghcb^)? attr-dict";
}

def X86_ValidationFlags : FlagWriteAttr<X86, "ValidationFlags", "validation_flags",
    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF]> {
  let summary = "Reverse-map status and the unchanged validation bit in CF";
}

def X86_RMPFlags : FlagWriteAttr<X86, "RMPFlags", "rmp_flags",
    [X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF]> {
  let summary = "Status flags returned by a reverse-map operation";
}

// The architecture defines these flags in terms of the return code
// without specifying an arithmetic operation that would reproduce them.
// Keep the observed bits as a second result of the same request.
class X86_RMPOp<string name> : X86_Op<name, [
    MemoryEffects<[MemRead, MemWrite]>, FlagsInterface]> {
  let results = (outs Bits<32>:$code, Bits<64>:$status);
  let extraClassDeclaration = [{
    ::bir::FlagWriteAttrInterface getFlagsAttr() {
      return RMPFlagsAttr::get(getContext());
    }
  }];
}

def X86_SplitPage : X86_RMPOp<"split_page"> {
  let summary = "Split a 2 MiB reverse-map entry into 512 page entries";
  let description = [{
    Preserve ownership, validation and access rights while advancing
    the guest physical address by 4 KiB per entry. Invalidate cached
    translations for the original large page. Return zero on success,
    or the reverse-map access, contention or page-state error in EAX.
  }];
  let arguments = (ins Bits<64>:$physical);
  let assemblyFormat = "`(` $physical `)` attr-dict";
}

def X86_UpdatePage : X86_RMPOp<"update_page"> {
  let summary = "Change the assignment of a system physical page";
  let description = [{
    Validate the proposed reverse-map entry against the current owner,
    page size and overlapping entries. Changing the owner, guest physical
    address or page size clears the validation bit. Return zero on
    success and leave the entry unchanged on failure.
  }];
  let arguments = (ins Bits<64>:$physical, Bits<128>:$entry);
  let assemblyFormat = "`(` $physical `,` $entry `)` attr-dict";
}

def X86_ValidatePage : X86_RMPOp<"validate_page"> {
  let summary = "Set or revoke validation of a guest page";
  let description = [{
    Translate the guest address and check ownership and page size
    before updating validation. A successful request returns zero.
    CF distinguishes an unchanged entry from one that was updated.
    Outside an active SNP guest the request succeeds with CF set.
  }];
  let arguments = (ins Bits<64>:$address, Bits<1>:$large, Bits<1>:$validate);
  let assemblyFormat = "`(` $address `,` $large `,` $validate `)` attr-dict";
  let extraClassDeclaration = [{
    ::bir::FlagWriteAttrInterface getFlagsAttr() {
      return ValidationFlagsAttr::get(getContext());
    }
  }];
}

def X86_AdjustPage : X86_RMPOp<"adjust_page"> {
  let summary = "Change guest page permissions at a less privileged VMPL";
  let description = [{
    Check the guest address, page size and target privilege level.
    The target may receive only permissions available to the caller.
    The VMSA bit controls designation as a virtual machine save area.
    Report errors in EAX without modifying the entry.
  }];
  let arguments = (ins Bits<64>:$address, Bits<1>:$large, Bits<8>:$vmpl,
                       Bits<8>:$permissions, Bits<1>:$vmsa);
  let assemblyFormat = [{
    `(` $address `,` $large `,` $vmpl `,` $permissions `,` $vmsa `)` attr-dict
  }];
}

def X86_DWordRef : Type<And<[BIR_Ref.predicate, SubstLeaves<"$_self",
    "::bir::getElementTypeOrSelf($_self)", Bits<32>.predicate>]>,
    "reference to a 32-bit word", "::bir::RefType">;

def X86_MontgomeryMultiply : X86_Op<"montgomery_multiply"> {
  let summary = "Resume a variable-length PadLock Montgomery product";
  let description = [{
    The inputs are little-endian arrays of size n bits. Each iteration
    adds the next word of the left operand times the right operand to
    the accumulator, then adds a multiple of the modulus chosen using
    its negated inverse modulo 2^32 and discards the low zero word.
    The accumulator has n + 128 bits. The caller performs the final
    conditional subtraction. Progress and the accumulator start at zero
    and survive interruption along with the 32-byte scratch area.
  }];
  let arguments = (ins
      Arg<X86_DWordRef, "left operand", [MemRead]>:$lhs,
      Arg<X86_DWordRef, "right operand", [MemRead]>:$rhs,
      Arg<X86_DWordRef, "modulus", [MemRead]>:$modulus,
      Arg<X86_DWordRef, "partial product", [MemRead, MemWrite]>:$product,
      Arg<X86_DWordRef, "scratch", [MemRead, MemWrite]>:$scratch,
      Bits<32>:$inverse, Bits<32>:$n, Bits<32>:$progress);
  let assemblyFormat = [{
    $lhs `,` $rhs `mod` $modulus `into` $product `using` $scratch
    `,` $inverse `,` $n `,` $progress attr-dict
  }];
}

def X86_HashState : Type<Or<[Bits<160>.predicate, Bits<256>.predicate]>,
    "SHA-1 or SHA-256 chaining state", "::bir::IntegerType">;

def X86_PadLockHash : X86_Op<"padlock_hash", [AllTypesMatch<["state", "digest"]>]> {
  let summary = "Continue the PadLock hash engine from its saved state";
  let description = [{
    A five-word state selects SHA-1 and an eight-word state selects
    SHA-256. The state holds consecutive little-endian 32-bit words.
    Read the remaining message from source and apply SHA padding using
    the total byte count, including bytes already compressed. With
    progress set to all ones, count instead denotes whole 64-byte
    blocks and the engine skips padding.
  }];
  let arguments = (ins X86_HashState:$state,
                       Arg<X86_ByteRef, "remaining bytes", [MemRead]>:$source,
                       Bits<64>:$count, Bits<32>:$progress);
  let results = (outs X86_HashState:$digest);
  let assemblyFormat = [{
    `(` $state `,` $source `,` $count `,` $progress `)` attr-dict `:` type($state)
  }];
}

def X86_PadLockKey : Resource<"::bir::x86::PadLockKeyResource">;

def X86_LoadPadLockKey : X86_Op<"load_padlock_key", [
    MemoryEffects<[MemWrite<X86_PadLockKey>]>]> {
  let summary = "Populate the PadLock key cache";
  let description = [{
    The key size and expansion bits in the control word select a
    user key or a sequence of precomputed 128-bit round keys. Retain
    the resulting schedule until the key-loaded flag is cleared.
  }];
  let arguments = (ins Arg<X86_ByteRef, "key material", [MemRead]>:$key,
                       Bits<128>:$control);
  let assemblyFormat = "$key `,` $control attr-dict";
}

def X86_PadLockAES : X86_Op<"padlock_aes", [
    MemoryEffects<[MemRead<X86_PadLockKey>]>]> {
  let summary = "Apply the programmed PadLock round sequence to one block";
  let description = [{
    Use the cached round keys and the round count in the low nibble
    of the control word. An inverse round sequence uses the decryption
    key order. The surrounding operations implement block chaining.
  }];
  let arguments = (ins Bits<128>:$input, Bits<128>:$control, Bits<1>:$inverse);
  let results = (outs Bits<128>:$result);
  let assemblyFormat = "`(` $input `,` $control `,` $inverse `)` attr-dict";
}

def X86_BindBuffer : Type<And<[BIR_Ref.predicate, SubstLeaves<"$_self",
    "::bir::getElementTypeOrSelf($_self)", Bits<2048>.predicate>]>,
    "reference to a 256-byte bind structure", "::bir::RefType">;

def X86_BindKey : X86_Op<"bind_key"> {
  let summary = "Bind two storage keys to this platform and a challenge";
  let description = [{
    Derive the wrapping key from the platform secret and the challenge.
    Optionally mix fresh entropy into the key pair before authenticating
    and encrypting it with a fresh IV. On success write the tag, IV,
    ciphertext and control byte to the output structure and return zero.
    Entropy failure returns a nonzero status without modifying the output.
    The challenge is excluded from the output.
  }];
  let arguments = (ins Bits<512>:$keys, Bits<256>:$challenge, Bits<1>:$randomize,
                       Arg<X86_BindBuffer, "bound keys", [MemWrite]>:$dest);
  let results = (outs Bits<64>:$status);
  let assemblyFormat = [{
    `(` $keys `,` $challenge `,` $randomize `into` $dest `)` attr-dict
  }];
}

def X86_PlatformKeys : Resource<"::bir::x86::PlatformKeysResource">;

class X86_ProgramKeyOp<string name> : X86_Op<name, [
    MemoryEffects<[MemWrite<X86_PlatformKeys>]>]> {
  let results = (outs Bits<64>:$status);
}

def X86_ProgramKey : X86_ProgramKeyOp<"program_key"> {
  let summary = "Program the memory or storage encryption key table";
  let description = [{
    Check the key ID, active algorithm and target against the platform
    configuration. Commands 0 and 1 supply key material directly or as
    entropy. Memory encryption also permits reverting to the default
    key (2) or disabling encryption (3). Return zero on success or a
    platform status code on failure. Invalid parameters raise #GP.
  }];
  let arguments = (ins Bits<1>:$storage, Bits<16>:$keyID,
                       Bits<2>:$command, Bits<16>:$algorithm,
                       Bits<512>:$data, Bits<512>:$tweak);
  let assemblyFormat = [{
    `(` $storage `,` $keyID `,` $command `,` $algorithm `,` $data `,` $tweak `)` attr-dict
  }];
}

def X86_ProgramBoundKey : X86_ProgramKeyOp<"program_bound_key"> {
  let summary = "Install a platform-bound key in the storage key table";
  let description = [{
    Validate the key ID and the selected storage algorithm, authenticate
    the bind structure and unwrap the data and tweak keys. Report the
    platform status without exposing the plaintext. Reserved fields in
    the bind structure cause #GP.
  }];
  let arguments = (ins Bits<16>:$keyID, Bits<16>:$algorithm, Bits<2048>:$bound);
  let assemblyFormat = "`(` $keyID `,` $algorithm `,` $bound `)` attr-dict";
}

def X86_PrepareLoader : X86_Op<"prepare_loader", [
    MemoryEffects<[MemWrite]>]> {
  let summary = "Initialize the processor and measure a secure loader";
  let description = [{
    Intercept the request before changing state if required by the
    hypervisor. Reset the execution environment as for INIT, enable
    flat 32-bit protected mode without paging, clear EFER and set the
    VM_CR launch controls. Protect the entire aligned 64 KiB loader
    block from DMA and extend the measurement with its first size
    bytes. The following stores establish the loader's entry state.
  }];
  let arguments = (ins Arg<X86_ByteRef, "physical loader block", [MemRead]>:$block,
                       Bits<16>:$size);
  let assemblyFormat = "$block `,` $size attr-dict";
}

def X86_SMXCapabilities : X86_Op<"smx_capabilities", [NoMemoryEffect]> {
  let summary = "Query one word of the processor and chipset SMX capabilities";
  let arguments = (ins Bits<32>:$index);
  let results = (outs Bits<32>:$mask);
  let assemblyFormat = "`(` $index `)` attr-dict";
}

def X86_SMXParameters : X86_Op<"smx_parameters", [NoMemoryEffect]> {
  let summary = "Read the indexed SMX parameter and its auxiliary fields";
  let arguments = (ins Bits<32>:$index);
  let results = (outs Bits<32>:$eax, Bits<32>:$ebx, Bits<32>:$ecx);
  let assemblyFormat = "`(` $index `)` attr-dict";
}

def X86_EnterAC : X86_Op<"enter_ac", [
    MemoryEffects<[MemWrite]>, DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Authenticate an execution module and call its entry point";
  let description = [{
    Check the physical module against the chipset key. On success
    enter authenticated code mode with interrupts masked, the caller's
    continuation in BX at the caller's address width, and the saved
    descriptor table and code selector in CX and DX.
  }];
  let arguments = (ins Arg<X86_ByteRef, "physical module", [MemRead]>:$module,
                       Bits<32>:$bytes, X86_Address:$continuation);
  let assemblyFormat = "$module `,` $bytes `return_to` $continuation attr-dict";
}

def X86_MeasuredLaunch : X86_Op<"measured_launch", [
    MemoryEffects<[MemWrite]>, DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Launch a measured environment through the authenticated SINIT module";
  let description = [{
    Rendezvous the other logical processors, verify the module, record
    its measurement and launch controls, and enter SINIT in protected
    mode. Invalid controls or platform state raise #GP.
  }];
  let arguments = (ins Arg<X86_ByteRef, "physical SINIT module", [MemRead]>:$module,
                       Bits<32>:$bytes, Bits<32>:$controls);
  let assemblyFormat = "$module `,` $bytes `,` $controls attr-dict";
}

def X86_ExitAC : X86_Op<"exit_ac", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Discard authenticated code RAM and flush cached translations";
  let assemblyFormat = "attr-dict";
}

def X86_MeasuredExit : X86_Op<"measured_exit", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "End measured execution and release the launch event masks";
  let assemblyFormat = "attr-dict";
}

def X86_UnmaskSMI : X86_Op<"unmask_smi", [NoMemoryEffect]> {
  let summary = "Unblock system management interrupts after a measured launch";
  let assemblyFormat = "attr-dict";
}

def X86_WakeProcessors : X86_Op<"wake_processors", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Release processors waiting at the measured launch rendezvous";
  let assemblyFormat = "attr-dict";
}

def X86_AdjustVirtualChildren : X86_Op<"adjust_virtual_children"> {
  let summary = "Atomically account for a virtual child of an enclave";
  let description = [{
    Verify that the page belongs to the supplied enclave. Increment
    or decrement its virtual child count while holding the EPC lock.
    Return 7 on a page conflict or 25 on decrement from zero, leaving
    the count unchanged. Return zero on success.
  }];
  let arguments = (ins Arg<X86_ByteRef, "enclave page", [MemRead]>:$page,
                       Arg<X86_ByteRef, "SECS", [MemRead, MemWrite]>:$secs,
                       Bits<1>:$increment);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $page `,` $secs `,` $increment `)` attr-dict";
}

def X86_SetEnclaveContext : X86_Op<"set_enclave_context"> {
  let summary = "Replace the context reported by ERDINFO for this enclave";
  let description = [{
    Write the supplied context to the SECS and return zero. If the
    SECS is busy return SGX_EPC_PAGE_CONFLICT without modifying it.
  }];
  let arguments = (ins Arg<X86_ByteRef, "SECS", [MemRead, MemWrite]>:$secs,
                       Bits<64>:$context);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $secs `,` $context `)` attr-dict";
}

def X86_CreateReport : X86_Op<"create_report"> {
  let summary = "Produce an enclave report authenticated for another enclave";
  let arguments = (ins Arg<X86_ByteRef, "target identity", [MemRead]>:$target,
                       Arg<X86_ByteRef, "report data", [MemRead]>:$data,
                       Arg<X86_ByteRef, "report", [MemWrite]>:$dest);
  let assemblyFormat = "$target `,` $data `into` $dest attr-dict";
}

def X86_GetEnclaveKey : X86_Op<"get_enclave_key"> {
  let summary = "Derive an enclave key from a key request";
  let description = [{
    Check the requested policy, versions and attributes against the
    running enclave. Write the 128-bit key only on success and return
    the SGX status.
  }];
  let arguments = (ins Arg<X86_ByteRef, "key request", [MemRead]>:$request,
                       Arg<X86_ByteRef, "key buffer", [MemWrite]>:$dest);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $request `into` $dest `)` attr-dict";
}

class X86_EnclaveTransfer<string name> : X86_Op<name, [
    DeclareOpInterfaceMethods<ControlFlowInterface>,
    MemoryEffects<[MemRead, MemWrite]>]>;

def X86_EnterEnclave : X86_EnclaveTransfer<"enter_enclave"> {
  let summary = "Enter an enclave through a thread control structure";
  let description = [{
    Validate and acquire the TCS, save the asynchronous exit pointer
    and enter the enclave at its base plus OENTRY. Supply the frame
    index in the accumulator and the continuation in the count register.
  }];
  let arguments = (ins X86_ByteRef:$tcs, X86_Address:$aep, X86_Address:$continuation);
  let assemblyFormat = "$tcs `,` $aep `return_to` $continuation attr-dict";
}

def X86_ResumeEnclave : X86_EnclaveTransfer<"resume_enclave"> {
  let summary = "Restore the interrupted enclave thread from its state save area";
  let arguments = (ins X86_ByteRef:$tcs, X86_Address:$aep);
  let assemblyFormat = "$tcs `,` $aep attr-dict";
}

def X86_ExitEnclave : X86_EnclaveTransfer<"exit_enclave"> {
  let summary = "Leave enclave mode and transfer to the supplied outside address";
  let description = [{
    Release the TCS, restore the saved segment and extended control
    state and return the asynchronous exit pointer in the count register.
    The stack pointer remains under software control.
  }];
  let arguments = (ins X86_Address:$target);
  let assemblyFormat = "$target attr-dict";
}

def X86_AcceptPage : X86_Op<"accept_page"> {
  let summary = "Accept a pending change to an enclave page";
  let description = [{
    Match SECINFO against the pending EPC metadata. The copy form
    initializes a new regular page from another enclave page before
    accepting it. On failure return the SGX status without copying.
  }];
  let arguments = (ins Arg<X86_ByteRef, "SECINFO", [MemRead]>:$info,
                       Arg<X86_ByteRef, "destination", [MemRead, MemWrite]>:$page,
                       Arg<Optional<X86_ByteRef>, "source", [MemRead]>:$source);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $info `,` $page (`from` $source^)? `)` attr-dict";
}

def X86_ExtendPagePermissions : X86_Op<"extend_page_permissions"> {
  let summary = "Add SECINFO permissions to a regular enclave page";
  let arguments = (ins Arg<X86_ByteRef, "SECINFO", [MemRead]>:$info,
                       Arg<X86_ByteRef, "EPC page", [MemRead, MemWrite]>:$page);
  let assemblyFormat = "$info `,` $page attr-dict";
}

def X86_VerifyReport : X86_Op<"verify_report"> {
  let summary = "Check the CPU security version and MAC of a TD report";
  let arguments = (ins Arg<X86_ByteRef, "report MAC structure", [MemRead]>:$report);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $report `)` attr-dict";
}

def X86_PopEnclaveFrame : X86_Op<"pop_enclave_frame", [
    MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Decrement the active thread's state save area frame index";
  let assemblyFormat = "attr-dict";
}

// PAGEINFO names additional buffers that are inaccessible through
// ordinary loads from the enclave page cache (EPC). Account for these
// indirect accesses as well as the explicit page references.
class X86_InstallPage<string name> : X86_Op<name, [MemoryEffects<[MemRead]>]> {
  let arguments = (ins Arg<X86_ByteRef, "PAGEINFO", [MemRead]>:$info,
                       Arg<X86_ByteRef, "EPC page", [MemWrite]>:$page);
  let assemblyFormat = "$info `into` $page attr-dict";
}

def X86_CreateEnclave : X86_InstallPage<"create_enclave"> {
  let summary = "Install an SECS and initialize the enclave measurement";
}
def X86_AddEnclavePage : X86_InstallPage<"add_enclave_page"> {
  let summary = "Copy an untrusted page into the EPC and measure its metadata";
}
def X86_AugmentEnclave : X86_InstallPage<"augment_enclave"> {
  let summary = "Allocate a pending zeroed page for a running enclave";
}

def X86_InitializeEnclave : X86_Op<"initialize_enclave"> {
  let summary = "Validate a signature and launch token against the final measurement";
  let arguments = (ins Arg<X86_ByteRef, "SIGSTRUCT", [MemRead]>:$signature,
                       Arg<X86_ByteRef, "SECS", [MemRead, MemWrite]>:$secs,
                       Arg<X86_ByteRef, "EINITTOKEN", [MemRead]>:$token);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $signature `,` $secs `,` $token `)` attr-dict";
}

def X86_ExtendMeasurement : X86_Op<"extend_measurement"> {
  let summary = "Extend MRENCLAVE with a 256-byte chunk and its enclave offset";
  let arguments = (ins Arg<X86_ByteRef, "SECS", [MemRead, MemWrite]>:$secs,
                       Arg<X86_ByteRef, "measured bytes", [MemRead]>:$chunk);
  let assemblyFormat = "$secs `,` $chunk attr-dict";
}

def X86_ReadDebugPage : X86_Op<"read_debug_page", [
    AllTypesMatch<["previous", "value"]>]> {
  let summary = "Read a debug enclave word and retain the old value on failure";
  let arguments = (ins Arg<X86_ByteRef, "EPC address", [MemRead]>:$address,
                       X86_Address:$previous);
  let results = (outs Bits<32>:$status, X86_Address:$value);
  let assemblyFormat = "`(` $address `,` $previous `)` attr-dict `:` type($value)";
}

def X86_WriteDebugPage : X86_Op<"write_debug_page"> {
  let summary = "Write a word to a debug enclave after checking its page type";
  let arguments = (ins Arg<X86_ByteRef, "EPC address", [MemWrite]>:$address,
                       X86_Address:$value);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $address `,` $value `)` attr-dict";
}

def X86_AllocateVersionArray : X86_Op<"allocate_version_array"> {
  let summary = "Initialize a free EPC page as a zeroed version array";
  let arguments = (ins Arg<X86_ByteRef, "version array", [MemWrite]>:$page);
  let assemblyFormat = "$page attr-dict";
}

class X86_PageStatus<string name> : X86_Op<name> {
  let arguments = (ins Arg<X86_ByteRef, "EPC page", [MemRead, MemWrite]>:$page);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $page `)` attr-dict";
}

def X86_RemoveEnclavePage : X86_PageStatus<"remove_enclave_page"> {
  let summary = "Detach a removable page from its enclave and free the EPC slot";
}
def X86_BlockEnclavePage : X86_PageStatus<"block_enclave_page"> {
  let summary = "Block new translations for an enclave page before eviction";
}

def X86_TrackEnclave : X86_Op<"track_enclave"> {
  let summary = "Start a translation tracking cycle for the owning enclave";
  let arguments = (ins Arg<X86_ByteRef, "SECS or child", [MemRead, MemWrite]>:$page,
                       Bits<1>:$reportConflicts);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $page `,` $reportConflicts `)` attr-dict";
}

class X86_ModifyPage<string name> : X86_Op<name> {
  let arguments = (ins Arg<X86_ByteRef, "SECINFO", [MemRead]>:$info,
                       Arg<X86_ByteRef, "EPC page", [MemRead, MemWrite]>:$page);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $info `,` $page `)` attr-dict";
}

def X86_RestrictPage : X86_ModifyPage<"restrict_page"> {
  let summary = "Restrict EPC page permissions and mark them for acceptance";
}
def X86_ChangePageType : X86_ModifyPage<"change_page_type"> {
  let summary = "Mark a page for a transition to a TCS or trimmed page";
}

def X86_LoadEnclavePage : X86_Op<"load_enclave_page", [MemoryEffects<[MemRead]>]> {
  let summary = "Authenticate and reload an evicted page using its version slot";
  let description = [{
    Verify the encrypted page against its paging metadata. Consume the
    version on success and set the specified blocked state. The conflict
    reporting forms return an SGX code instead of raising #GP on contention.
  }];
  let arguments = (ins Arg<X86_ByteRef, "PAGEINFO", [MemRead]>:$info,
                       Arg<X86_ByteRef, "EPC page", [MemWrite]>:$page,
                       Arg<X86_ByteRef, "version slot", [MemRead, MemWrite]>:$slot,
                       Bits<1>:$blocked, Bits<1>:$reportConflicts);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = [{
    `(` $info `,` $page `,` $slot `,` $blocked `,` $reportConflicts `)` attr-dict
  }];
}

def X86_EvictEnclavePage : X86_Op<"evict_enclave_page", [MemoryEffects<[MemWrite]>]> {
  let summary = "Encrypt and evict a tracked EPC page, recording its version";
  let arguments = (ins Arg<X86_ByteRef, "PAGEINFO", [MemRead, MemWrite]>:$info,
                       Arg<X86_ByteRef, "EPC page", [MemRead, MemWrite]>:$page,
                       Arg<X86_ByteRef, "version slot", [MemRead, MemWrite]>:$slot);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $info `,` $page `,` $slot `)` attr-dict";
}

def X86_ReadPageInfo : X86_Op<"read_page_info"> {
  let summary = "Report EPC page attributes and the owning enclave context";
  let arguments = (ins Arg<X86_ByteRef, "RDINFO", [MemWrite]>:$dest,
                       Arg<X86_ByteRef, "EPC page", [MemRead]>:$page);
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` $dest `,` $page `)` attr-dict";
}

def X86_UpdateSecurityVersion : X86_Op<"update_security_version", [
    MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Advance the SGX security version and replace the paging key";
  let description = [{
    Refuse to rotate the key while valid EPC pages remain. A current
    security version returns SGX_NO_UPDATE without rotating the key.
  }];
  let results = (outs Bits<32>:$status);
  let assemblyFormat = "`(` `)` attr-dict";
}

def X86_TDCall : X86_Op<"td_call", [
    MemoryEffects<[MemRead, MemWrite]>,
    DeclareOpInterfaceMethods<ControlFlowInterface>,
    AllTypesMatch<["function", "argument"]>]> {
  let summary = "Exit a VMX guest to request a trust domain service";
  let description = [{
    Generate VM exit reason 77 with zero qualification. A trust
    domain exits to its TDX module. An ordinary guest exits to its
    hypervisor. The monitor defines the register convention for each
    service, including which registers a guest may share with the host.
  }];
  let arguments = (ins Bits<64>:$current, X86_Address:$function,
                       X86_Address:$argument);
  let assemblyFormat = "`(` $current `,` $function `,` $argument `)` attr-dict";
}

def X86_CallSEAM : X86_VMXOp<"call_seam", [
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Enter the TDX module or its loader through the SEAM-transfer VMCS";
  let description = [{
    The top bit of the service number selects the loader. If disabled,
    unavailable or contended, return VMfailInvalid. Otherwise save the
    caller's state with exit reason 76, link its VMCS into the transfer
    VMCS and enter the requested sub-mode with NMIs and SMIs blocked.
  }];
  let arguments = (ins Bits<64>:$current, Bits<64>:$service);
  let assemblyFormat = "`(` $current `,` $service `)` attr-dict";
}

def X86_InterceptSEAMCall : X86_Op<"intercept_seam_call", [
    MemoryEffects<[MemRead, MemWrite]>,
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Exit a VMX guest with SEAMCALL reason 76 and zero qualification";
  let arguments = (ins Bits<64>:$current);
  let assemblyFormat = "`(` $current `)` attr-dict";
}

def X86_ReturnFromSEAM : X86_VMXOp<"return_from_seam", [
    DeclareOpInterfaceMethods<ControlFlowInterface>]> {
  let summary = "Restore the caller of the TDX module or its loader";
  let description = [{
    Validate the transfer VMCS and perform the return as a VM entry.
    Restore the linked VMCS on a module return. A loader return leaves
    no current VMCS and invalidates all translations. Only a failed
    entry returns VMX status to the current instruction stream.
  }];
  let arguments = (ins Bits<64>:$current, Bits<1>:$loader);
  let assemblyFormat = "`(` $current `,` $loader `)` attr-dict";
}

def X86_SEAMCapabilities : X86_Op<"seam_capabilities", [NoMemoryEffect]> {
  let summary = "Query the supported SEAM operation numbers";
  let results = (outs Bits<64>:$mask);
  let assemblyFormat = "`(` `)` attr-dict";
}

def X86_SEAMFeatures : X86_Op<"seam_features", [NoMemoryEffect]> {
  let summary = "Query supported sealing key sizes and cache controls";
  let results = (outs Bits<64>:$mask);
  let assemblyFormat = "`(` `)` attr-dict";
}

def X86_ClearSEAMDatabase : X86_Op<"clear_seam_database", [MemoryEffects<[MemWrite]>]> {
  let summary = "Discard all installed module records and reset the insertion index";
  let assemblyFormat = "attr-dict";
}

def X86_InsertSEAMRecord : X86_Op<"insert_seam_record", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Record the current module measurement, attributes and a fresh nonce";
  let description = [{
    Append to the SEAM database and refresh the pending report key
    under the security version lock. A full database, unavailable
    entropy or contention returns an error code without inserting.
  }];
  let results = (outs Bits<64>:$status);
  let assemblyFormat = "`(` `)` attr-dict";
}

def X86_SEAMDatabaseReference : X86_Op<"seam_database_reference", [MemoryEffects<[MemRead]>]> {
  let summary = "Query the last installed module record and database capacity";
  let description = [{
    Always return the database capacity. An empty database reports an
    error and provides no valid index or nonce.
  }];
  let results = (outs Bits<64>:$status, Bits<64>:$index,
                      Bits<256>:$nonce, Bits<64>:$capacity);
  let assemblyFormat = "`(` `)` attr-dict";
}

class X86_SEAMReportOp<string name> : X86_Op<name, [MemoryEffects<[MemRead]>]> {
  let results = (outs Bits<64>:$status);
}

def X86_SEAMReport : X86_SEAMReportOp<"seam_report"> {
  let summary = "Authenticate the current module's measurements and guest report data";
  let arguments = (ins Arg<X86_ByteRef, "report", [MemWrite]>:$dest,
                       Bits<64>:$kind, Arg<X86_ByteRef, "data", [MemRead]>:$data,
                       Arg<X86_ByteRef, "TEE information hash", [MemRead]>:$hash);
  let assemblyFormat = "`(` $dest `,` $kind `,` $data `,` $hash `)` attr-dict";
}

def X86_SEAMDatabaseReport : X86_SEAMReportOp<"seam_database_report"> {
  let summary = "Report a previously installed module after checking its index and nonce";
  let arguments = (ins Arg<X86_ByteRef, "report", [MemWrite]>:$dest,
                       Bits<64>:$kind, Arg<X86_ByteRef, "data", [MemRead]>:$data,
                       Arg<X86_ByteRef, "TEE information hash", [MemRead]>:$hash,
                       Bits<64>:$index, Bits<256>:$nonce);
  let assemblyFormat = [{
    `(` $dest `,` $kind `,` $data `,` $hash `,` $index `,` $nonce `)` attr-dict
  }];
}

def X86_VerifySEAMReport : X86_SEAMReportOp<"verify_seam_report"> {
  let summary = "Verify the processor version and MAC of a SEAM report";
  let arguments = (ins Bits<2048>:$report);
  let assemblyFormat = "`(` $report `)` attr-dict";
}

def X86_UpdateReportKey : X86_Op<"update_report_key", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "Publish the SEAM report key and security versions to the security engine";
  let assemblyFormat = "attr-dict";
}

def X86_GetSEAMKey : X86_Op<"get_seam_key", [MemoryEffects<[MemRead]>]> {
  let summary = "Derive a module or loader sealing key for the requested version";
  let description = [{
    Validate the key request, including its reserved fields and security
    version. On success write the 256-bit sealing key. A failed request
    leaves the destination unchanged.
  }];
  let arguments = (ins Arg<X86_ByteRef, "key request", [MemRead]>:$request,
                       Arg<X86_ByteRef, "key", [MemWrite]>:$dest);
  let results = (outs Bits<64>:$status);
  let assemblyFormat = "`(` $request `into` $dest `)` attr-dict";
}

class X86_IndexedStorage<string name, int width = 32> : X86_Op<name, [NoMemoryEffect,
    PredOpTrait<"expected a reference to i64",
      SubstLeaves<"$_self", "::bir::getElementTypeOrSelf($result.getType())",
                  Bits<64>.predicate>>]> {
  let arguments = (ins Bits<width>:$index);
  let results = (outs BIR_Ref:$result);
  let assemblyFormat = "`(` $index `)` `:` type($result) attr-dict";
}

def X86_MSR : X86_IndexedStorage<"msr"> {
  let summary = "Select a model-specific register by its 32-bit number";
  let description = [{
    A load reads the selected register. A store has the ordering of WRMSR
    for that register unless it carries the non-serializing attribute.
    Forming the reference has no effect on processor state.
  }];
}

def X86_UserMSR : X86_IndexedStorage<"user_msr", 64> {
  let summary = "Select an MSR subject to the user MSR access permissions";
  let description = [{
    The reference aliases the same numbered MSR. Retain all bits of a
    register index for permission checks. Immediate indices are unsigned.
    A store through this reference is non-serializing.
  }];
}

def X86_NonSerializing : AttrDef<X86, "NonSerializing"> {
  let mnemonic = "non_serializing";
  let summary = "Write an MSR without serializing instruction execution";
}

def X86_PerformanceCounter : X86_IndexedStorage<"pmc"> {
  let summary = "Select a performance counter for RDPMC";
  let description = [{
    ECX selects the counter and the counter class. The architecture
    determines which bits of the counter are implemented. The load
    samples the counter once before splitting the result into EDX:EAX.
  }];
}

def X86_ProcessorRegister : X86_IndexedStorage<"processor_register"> {
  let summary = "Select a processor register in the RDPRU address space";
  let description = [{
    The processor interprets ECX in the RDPRU numbering space. Its
    indices are independent of performance counter and MSR numbers.
  }];
}

def X86_Port : X86_Op<"port", [NoMemoryEffect]> {
  let summary = "Form a reference in the X86 I/O port address space";
  let description = [{
    The 16-bit port number is independent of the transfer width. A load or
    store through this reference transfers one byte, word or doubleword.
    Forming the reference does not access the device.
  }];
  let arguments = (ins Bits<16>:$number);
  let results = (outs BIR_Ref:$result);
  let assemblyFormat = "`(` $number `)` `:` type($result) attr-dict";
  let hasVerifier = 1;
}

def X86_RandomFlags : FlagWriteAttr<X86, "RandomFlags", "random_flags",
    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF]> {
  let summary = "Copy the success bit into CF and clear the other status flags";
}

def X86_Word : Type<Or<[Bits<16>.predicate, Bits<32>.predicate,
                        Bits<64>.predicate]>,
                    "16-, 32- or 64-bit integer", "::bir::IntegerType">;

def X86_FrameWidth : PredAttrTrait<"frame width is 16, 32 or 64 bits",
    CPred<"$width == 16 || $width == 32 || $width == 64">>;

def X86_FarReturn : AttrDef<X86, "FarReturn", [X86_FrameWidth]> {
  let mnemonic = "far_return";
  let summary = "Restore the return offset and CS from a far call frame";
  let description = [{
    Each stack slot has the indicated width in bits. Discard the specified
    number of argument bytes after popping the return pair. Returning to an
    outer privilege level also restores the caller's stack and discards the
    same number of argument bytes on that stack.
  }];
  let parameters = (ins "unsigned":$width, "uint16_t":$argumentBytes);
  let assemblyFormat = "`<` params `>`";
}

def X86_InterruptReturn : AttrDef<X86, "InterruptReturn", [X86_FrameWidth]> {
  let mnemonic = "interrupt_return";
  let summary = "Restore the interrupted context from an interrupt frame";
  let description = [{
    Restore IP, CS and the writable flag bits from slots of the given width.
    Restore the saved stack on a privilege change or a 64-bit return. Nested
    tasks use the previous task link instead of an interrupt frame.
  }];
  let parameters = (ins "unsigned":$width);
  let assemblyFormat = "`<` params `>`";
}

def X86_UserInterruptReturn : AttrDef<X86, "UserInterruptReturn"> {
  let mnemonic = "user_interrupt_return";
  let summary = "Resume execution after a user interrupt";
  let description = [{
    Restore RIP, the flag bits selected by 0x254dd5 and RSP from three
    consecutive quadwords. Leave CS unchanged and enable user interrupts.
  }];
}

class X86_FarTransfer<string name> : X86_Op<name, [
    DeclareOpInterfaceMethods<ControlFlowInterface>,
    MemoryEffects<[MemRead, MemWrite]>,
    PredOpTrait<"expected a 16- or 32-bit real-mode offset",
      CPred<"!$realMode || ::bir::cast<::bir::IntegerType>($offset.getType()).getWidth() != 64">>]> {
  let arguments = (ins Bits<16>:$selector, X86_Word:$offset, BIR_UnitAttr:$realMode);
  let assemblyFormat = [{
    `(` $selector `,` $offset `)` (`real` $realMode^)? attr-dict
  }];
}

def X86_FarCall : X86_FarTransfer<"far_call"> {
  let summary = "Call across code segments";
  let description = [{
    Resolve the selector and offset and save the old CS and return IP
    using the call linkage selected by the destination. A call gate
    supplies its own entry offset and may switch stacks. In real mode
    the selector directly supplies the new segment base in paragraphs.
  }];
}

def X86_FarJump : X86_FarTransfer<"far_jump"> {
  let summary = "Transfer to a new code segment and offset";
  let description = [{
    Install the destination CS and IP after resolving the selector and
    checking the transfer. In protected mode the selector can name a gate
    or a task in place of a code descriptor. Real mode takes the offset
    directly and forms the segment base from the selector.
  }];
}

class X86_RandomOp<string name> : X86_Op<name, [NoMemoryEffect, FlagsInterface]> {
  let description = [{
    Return a word and a success bit from a single request to the hardware
    random source. When the source is empty the word is zero and CF clears.
    A successful request can also return zero. Consumers must test the
    success bit, and independent requests cannot be commoned.
  }];
  let results = (outs X86_Word:$word, Bits<1>:$available);
  let assemblyFormat = "`:` type($word) attr-dict";
  let extraClassDeclaration = [{
    ::bir::FlagWriteAttrInterface getFlagsAttr() {
      return RandomFlagsAttr::get(getContext());
    }
  }];
}

def X86_RDRAND : X86_RandomOp<"rdrand"> {
  let summary = "Sample the hardware random number generator";
}

def X86_RDSEED : X86_RandomOp<"rdseed"> {
  let summary = "Obtain seed material from the hardware entropy source";
}

//===----------------------------------------------------------------------===//
// Key Locker
//===----------------------------------------------------------------------===//

def X86_WrappingKey : Resource<"::bir::x86::WrappingKeyResource">;

def X86_InstallWrappingKey : X86_Op<"install_wrapping_key", [
    MemoryEffects<[MemWrite<X86_WrappingKey>]>]> {
  let summary = "Install the processor's internal wrapping key";
  let description = [{
    Install the integrity and encryption keys together with the backup
    restriction. The randomized form mixes 384 bits from the hardware
    random source into the supplied material. If entropy is unavailable
    the operation returns true and keeps the previous key and controls.
    No instruction can read the installed key as plaintext.
  }];
  let arguments = (ins Bits<128>:$integrity, Bits<256>:$encryption,
                       Bits<1>:$noBackup, Bits<1>:$randomize);
  let results = (outs Bits<1>:$failed);
  let assemblyFormat = [{
    `(` $integrity `,` $encryption `,` $noBackup `,` $randomize `)` attr-dict
  }];
}

def X86_AESKey : Type<Or<[Bits<128>.predicate, Bits<256>.predicate]>,
                      "128- or 256-bit AES key", "::bir::IntegerType">;

def X86_WrapKey : X86_Op<"wrap_key", [
    MemoryEffects<[MemRead<X86_WrappingKey>]>,
    AllTypesMatch<["key", "ciphertext"]>]> {
  let summary = "Authenticate metadata and wrap an AES key under the internal key";
  let description = [{
    Use the processor's Key Locker wrapping algorithm with the metadata
    as authenticated data. Return the integrity tag, encrypted key and
    the five control bits of the wrapping key used for this handle.
    The ciphertext has the same width as the plaintext.
  }];
  let arguments = (ins X86_AESKey:$key, Bits<128>:$metadata);
  let results = (outs Bits<128>:$tag, X86_AESKey:$ciphertext, Bits<5>:$controls);
  let assemblyFormat = "`(` $key `,` $metadata `)` `:` type($ciphertext) attr-dict";
}

def X86_KeyHandle : Type<Or<[Bits<384>.predicate, Bits<512>.predicate]>,
                         "384- or 512-bit Key Locker handle", "::bir::IntegerType">;

def X86_HandleFlags : FlagWriteAttr<X86, "HandleFlags", "handle_flags",
    [X86_CF, X86_PF, X86_AF, X86_ZF, X86_SF, X86_OF]> {
  let summary = "Report handle rejection in ZF and clear the other arithmetic flags";
}

def X86_CryptWithHandle : X86_Op<"crypt_with_handle", [
    MemoryEffects<[MemRead<X86_WrappingKey>]>, FlagsInterface,
    RangedTypesMatchWith<"expected one result per input block",
                         "blocks", "transformed",
                         "llvm::make_range($_self.begin(), $_self.end())">]> {
  let summary = "Transform one or eight AES blocks using an authenticated handle";
  let description = [{
    Reject disallowed metadata before authenticating the handle under
    the processor's internal wrapping key. A 384-bit handle selects
    AES-128 and a 512-bit handle selects AES-256. Authenticate once
    for all blocks. The key stays internal to the processor. On failure
    set the first result and suppress all destination writes.
  }];
  let arguments = (ins X86_KeyHandle:$handle, Bits<1>:$allowed,
                       Variadic<Bits<128>>:$blocks, BIR_UnitAttr:$decrypt);
  let results = (outs Bits<1>:$rejected, Variadic<Bits<128>>:$transformed);
  let assemblyFormat = [{
    (`decrypt` $decrypt^)? `(` $handle `,` $allowed `,`
    custom<AESBlocks>($blocks, type($blocks)) `)` attr-dict
  }];
  let hasVerifier = 1;
  let extraClassDeclaration = [{
    ::bir::FlagWriteAttrInterface getFlagsAttr() {
      return HandleFlagsAttr::get(getContext());
    }
  }];
}

def X86_PadLockRandom : X86_Op<"padlock_random", [NoMemoryEffect]> {
  let summary = "Poll the PadLock random source";
  let description = [{
    Consume one full hardware buffer when available. The quality
    selector chooses 8, 4, 2 or 1 random bytes respectively. Unused
    high bits of the sample are zero. The availability bit belongs to
    the same observation as the sample. Independent polls can differ.
  }];
  let arguments = (ins Bits<2>:$quality);
  let results = (outs Bits<64>:$sample, Bits<1>:$available);
  let assemblyFormat = "`(` $quality `)` attr-dict";
}

def X86_CPUID : X86_Op<"cpuid"> {
  let summary = "Query processor identification and feature information";
  let description = [{
    The values of EAX and ECX select the leaf and subleaf. The four results
    are the low 32 bits of EAX, EBX, ECX and EDX, in that order. Each result
    refers to the same query. The query preserves the arithmetic flags.

    On processors with the Intel microcode update facility, executing
    CPUID also updates IA32_BIOS_SIGN_ID. The optional destination records
    that possible write independently of the four results. Omit it for
    feature lookups performed as part of other instructions.
  }];
  let arguments = (ins Bits<32>:$leaf, Bits<32>:$subleaf,
      Arg<Optional<BIR_Ref>, "microcode update signature", [MemWrite]>:$signature);
  let results = (outs Bits<32>:$eax, Bits<32>:$ebx,
                      Bits<32>:$ecx, Bits<32>:$edx);
  let assemblyFormat = [{
    `(` $leaf `,` $subleaf `)` (`signature` $signature^)? attr-dict
  }];
  let hasVerifier = 1;
  let extraClassDeclaration = [{
    static constexpr unsigned biosSignID = 0x8b;
  }];
}

#endif // BIR_ARCHITECTURE_X86_IL_X86_TD
