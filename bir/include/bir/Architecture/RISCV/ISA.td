//===- ISA.td - RISC-V ISA extensions ----------------------*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "mlir/IR/EnumAttr.td"

// An ISA extension may imply others even when it defines no instructions.
// Instruction encodings are supplied separately by riscv-opcodes.
class RISCVExtension<int id, int major = 1, int minor = 0,
                     list<I32EnumCase> dependencies = []>
    : I32EnumCase<!substr(NAME, 3), id, !tolower(!substr(NAME, 3))> {
  int majorVersion = major;
  int minorVersion = minor;
  list<I32EnumCase> implies = dependencies;
  bit experimental = false;
  int minVLen = 0;
}

class RISCVVectorLength<int id, int vectorLength, list<I32EnumCase> deps = []>
    : RISCVExtension<id, 1, 0, deps> {
  let minVLen = vectorLength;
}

// Versionless drafts follow the pinned opcode snapshot. A zero revision
// does not imply a published 0.0 specification.
class RISCVDraft<int id, list<I32EnumCase> deps = [], int minor = 0>
    : RISCVExtension<id, 0, minor, deps> {
  let experimental = true;
}

defset list<I32EnumCase> extensions = {
  def RV_I : RISCVExtension<0, 2, 1>;
  def RV_E : RISCVExtension<1, 2, 0>;
  def RV_Zicsr : RISCVExtension<2, 2, 0>;
  def RV_Zifencei : RISCVExtension<3, 2, 0>;
  def RV_Zmmul : RISCVExtension<4>;
  def RV_M : RISCVExtension<5, 2, 0, [RV_Zmmul]>;
  def RV_Zaamo : RISCVExtension<6>;
  def RV_Zalrsc : RISCVExtension<7>;
  def RV_A : RISCVExtension<8, 2, 1, [RV_Zaamo, RV_Zalrsc]>;
  def RV_F : RISCVExtension<9, 2, 2, [RV_Zicsr]>;
  def RV_D : RISCVExtension<10, 2, 2, [RV_F]>;
  def RV_Q : RISCVExtension<11, 2, 2, [RV_D]>;
  def RV_Zca : RISCVExtension<12>;
  def RV_C : RISCVExtension<13, 2, 0, [RV_Zca]>;
  def RV_Zba : RISCVExtension<14>;
  def RV_Zbb : RISCVExtension<15>;
  def RV_Zbc : RISCVExtension<16>;
  def RV_Zbs : RISCVExtension<17>;
  def RV_B : RISCVExtension<18, 1, 0, [RV_Zba, RV_Zbb, RV_Zbs]>;
  def RV_S : RISCVExtension<111, 1, 0, [RV_Zicsr]>;
  def RV_H : RISCVExtension<19, 1, 0, [RV_S]>;

  def RV_Zicntr : RISCVExtension<20, 2, 0, [RV_Zicsr]>;
  def RV_Zihpm : RISCVExtension<21, 2, 0, [RV_Zicsr]>;
  def RV_Zihintpause : RISCVExtension<22, 2, 0>;
  def RV_Zihintntl : RISCVExtension<23>;
  def RV_Zicond : RISCVExtension<24>;
  def RV_Zicbom : RISCVExtension<25>;
  def RV_Zicboz : RISCVExtension<26>;
  def RV_Zicbop : RISCVExtension<27>;
  def RV_Zicfilp : RISCVExtension<28, 1, 0, [RV_Zicsr]>;
  def RV_Zimop : RISCVExtension<29>;
  def RV_Zicfiss : RISCVExtension<30, 1, 0, [RV_Zicsr, RV_Zimop]>;
  def RV_Zilsd : RISCVExtension<31>;
  def RV_Zilx : RISCVExtension<32, 0, 1> {
    let experimental = true;
  }

  def RV_Zabha : RISCVExtension<33, 1, 0, [RV_Zaamo]>;
  def RV_Zacas : RISCVExtension<34, 1, 0, [RV_Zaamo]>;
  def RV_Zalasr : RISCVExtension<35>;
  def RV_Zawrs : RISCVExtension<36, 1, 0, [RV_Zalrsc]>;

  def RV_Zfa : RISCVExtension<37, 1, 0, [RV_F]>;
  def RV_Zfhmin : RISCVExtension<38, 1, 0, [RV_F]>;
  def RV_Zfh : RISCVExtension<39, 1, 0, [RV_Zfhmin]>;
  def RV_Zfbfmin : RISCVExtension<40, 1, 0, [RV_F]>;
  def RV_Zfinx : RISCVExtension<41, 1, 0, [RV_Zicsr]>;
  def RV_Zdinx : RISCVExtension<42, 1, 0, [RV_Zfinx]>;
  def RV_Zhinxmin : RISCVExtension<43, 1, 0, [RV_Zfinx]>;
  def RV_Zhinx : RISCVExtension<44, 1, 0, [RV_Zhinxmin]>;

  def RV_Zcb : RISCVExtension<45, 1, 0, [RV_Zca]>;
  def RV_Zcd : RISCVExtension<46, 1, 0, [RV_Zca, RV_D]>;
  def RV_Zcf : RISCVExtension<47, 1, 0, [RV_Zca, RV_F]>;
  def RV_Zclsd : RISCVExtension<48, 1, 0, [RV_Zca, RV_Zilsd]>;
  def RV_Zcmop : RISCVExtension<49, 1, 0, [RV_Zca]>;
  def RV_Zcmp : RISCVExtension<50, 1, 0, [RV_Zca]>;
  def RV_Zcmt : RISCVExtension<51, 1, 0, [RV_Zca, RV_Zicsr]>;
  def RV_Zce : RISCVExtension<52, 1, 0, [RV_Zcb, RV_Zcmp, RV_Zcmt]>;

  def RV_Zbkb : RISCVExtension<53>;
  def RV_Zbkc : RISCVExtension<54>;
  def RV_Zbkx : RISCVExtension<55>;
  def RV_Zknd : RISCVExtension<56>;
  def RV_Zkne : RISCVExtension<57>;
  def RV_Zknh : RISCVExtension<58>;
  def RV_Zkr : RISCVExtension<59, 1, 0, [RV_Zicsr]>;
  def RV_Zksed : RISCVExtension<60>;
  def RV_Zksh : RISCVExtension<61>;
  def RV_Zkt : RISCVExtension<62>;
  def RV_Zkn : RISCVExtension<63, 1, 0, [RV_Zbkb, RV_Zbkc, RV_Zbkx, RV_Zknd, RV_Zkne, RV_Zknh]>;
  def RV_Zks : RISCVExtension<64, 1, 0, [RV_Zbkb, RV_Zbkc, RV_Zbkx, RV_Zksed, RV_Zksh]>;
  def RV_Zk : RISCVExtension<65, 1, 0, [RV_Zkn, RV_Zkr, RV_Zkt]>;

  def RV_Zvl32b : RISCVVectorLength<66, 32>;
  def RV_Zvl64b : RISCVVectorLength<67, 64, [RV_Zvl32b]>;
  def RV_Zvl128b : RISCVVectorLength<68, 128, [RV_Zvl64b]>;
  def RV_Zvl256b : RISCVVectorLength<69, 256, [RV_Zvl128b]>;
  def RV_Zvl512b : RISCVVectorLength<70, 512, [RV_Zvl256b]>;
  def RV_Zvl1024b : RISCVVectorLength<71, 1024, [RV_Zvl512b]>;
  def RV_Zvl2048b : RISCVVectorLength<72, 2048, [RV_Zvl1024b]>;
  def RV_Zvl4096b : RISCVVectorLength<73, 4096, [RV_Zvl2048b]>;
  def RV_Zvl8192b : RISCVVectorLength<74, 8192, [RV_Zvl4096b]>;
  def RV_Zvl16384b : RISCVVectorLength<75, 16384, [RV_Zvl8192b]>;
  def RV_Zvl32768b : RISCVVectorLength<76, 32768, [RV_Zvl16384b]>;
  def RV_Zvl65536b : RISCVVectorLength<77, 65536, [RV_Zvl32768b]>;

  def RV_Zve32x : RISCVExtension<78, 1, 0, [RV_Zicsr, RV_Zvl32b]>;
  def RV_Zve32f : RISCVExtension<79, 1, 0, [RV_Zve32x, RV_F]>;
  def RV_Zve64x : RISCVExtension<80, 1, 0, [RV_Zve32x, RV_Zvl64b]>;
  def RV_Zve64f : RISCVExtension<81, 1, 0, [RV_Zve64x, RV_Zve32f]>;
  def RV_Zve64d : RISCVExtension<82, 1, 0, [RV_Zve64f, RV_D]>;
  def RV_V : RISCVExtension<83, 1, 0, [RV_Zve64d, RV_Zvl128b]>;
  def RV_Zvfhmin : RISCVExtension<84, 1, 0, [RV_Zve32f]>;
  def RV_Zvfh : RISCVExtension<85, 1, 0, [RV_Zvfhmin, RV_Zfhmin]>;
  def RV_Zvkb : RISCVExtension<86, 1, 0, [RV_Zve32x]>;
  def RV_Zvbb : RISCVExtension<87, 1, 0, [RV_Zvkb]>;
  def RV_Zvbc : RISCVExtension<88, 1, 0, [RV_Zve64x]>;
  def RV_Zvkg : RISCVExtension<89, 1, 0, [RV_Zve32x]>;
  def RV_Zvkned : RISCVExtension<90, 1, 0, [RV_Zve32x]>;
  def RV_Zvknha : RISCVExtension<91, 1, 0, [RV_Zve32x]>;
  def RV_Zvknhb : RISCVExtension<92, 1, 0, [RV_Zve64x, RV_Zvknha]>;
  def RV_Zvksed : RISCVExtension<93, 1, 0, [RV_Zve32x]>;
  def RV_Zvksh : RISCVExtension<94, 1, 0, [RV_Zve32x]>;
  def RV_Zvkt : RISCVExtension<95, 1, 0, [RV_Zve32x]>;
  def RV_Zvkn : RISCVExtension<96, 1, 0, [RV_Zvkned, RV_Zvknhb, RV_Zvkb, RV_Zvkt]>;
  def RV_Zvknc : RISCVExtension<97, 1, 0, [RV_Zvkn, RV_Zvbc]>;
  def RV_Zvkng : RISCVExtension<98, 1, 0, [RV_Zvkn, RV_Zvkg]>;
  def RV_Zvks : RISCVExtension<99, 1, 0, [RV_Zvksed, RV_Zvksh, RV_Zvkb, RV_Zvkt]>;
  def RV_Zvksc : RISCVExtension<100, 1, 0, [RV_Zvks, RV_Zvbc]>;
  def RV_Zvksg : RISCVExtension<101, 1, 0, [RV_Zvks, RV_Zvkg]>;
  def RV_Zvfbfmin : RISCVExtension<102, 1, 0, [RV_Zve32f]>;
  def RV_Zvfbfwma : RISCVExtension<103, 1, 0, [RV_Zvfbfmin, RV_Zfbfmin]>;

  def RV_Smrnmi : RISCVExtension<104>;
  def RV_Svinval : RISCVExtension<105>;
  def RV_Svnapot : RISCVExtension<106>;
  def RV_Svpbmt : RISCVExtension<107>;
  def RV_Sstc : RISCVExtension<108>;
  def RV_Smstateen : RISCVExtension<109>;
  def RV_Sscofpmf : RISCVExtension<110>;
  def RV_Sdext : RISCVExtension<112>;
  def RV_Ssctr : RISCVExtension<113, 1, 0, [RV_S]>;
  def RV_P : RISCVDraft<114, [RV_Zmmul, RV_Zba, RV_Zbb, RV_Zicsr], 21>;
  def RV_Zibi : RISCVExtension<115>;
  def RV_Zabhlrsc : RISCVDraft<116, [RV_Zalrsc]>;
  def RV_Zbp : RISCVDraft<117>;

  def RV_Zvabd : RISCVDraft<118, [RV_Zve32x], 9>;
  def RV_Zvdot4a : RISCVDraft<119, [RV_Zve32x]>;
  def RV_Zvfbdota32f : RISCVDraft<120, [RV_Zve32f], 2>;
  def RV_Zvfofp4min : RISCVDraft<121, [RV_Zve32f]>;
  def RV_Zvfofp8min : RISCVDraft<122, [RV_Zve32f], 9>;
  def RV_Zvfqwbdota8f : RISCVDraft<123, [RV_Zve32f], 2>;
  def RV_Zvfqwdota8f : RISCVDraft<124, [RV_Zve32f], 2>;
  def RV_Zvfwbdota16bf : RISCVDraft<125, [RV_Zve32f], 2>;
  def RV_Zvfwdota16bf : RISCVDraft<126, [RV_Zve32f], 2>;
  def RV_Zvqwbdota8i : RISCVDraft<127, [RV_Zve32x], 2>;
  def RV_Zvqwdota8i : RISCVDraft<128, [RV_Zve32x], 2>;
  def RV_Zvzip : RISCVDraft<129, [RV_Zve32x], 3>;
  def RV_Zvtbase : RISCVDraft<130, [RV_Zve32x]>;
  def RV_Zvt16e : RISCVDraft<131, [RV_Zvtbase]>;
  def RV_Zvt64e : RISCVDraft<132, [RV_Zvtbase]>;
  def RV_Zvt8e : RISCVDraft<133, [RV_Zvtbase]>;
  def RV_Zvtbf16fmm : RISCVDraft<134, [RV_Zvtbase, RV_Zve32f]>;
  def RV_Zvtdmm : RISCVDraft<135, [RV_Zvtbase, RV_Zve64d]>;
  def RV_Zvtfmm : RISCVDraft<136, [RV_Zvtbase, RV_Zve32f]>;
  def RV_Zvtfp16fmm : RISCVDraft<137, [RV_Zvtbase, RV_Zve32f]>;
  def RV_Zvti8i32mm : RISCVDraft<138, [RV_Zvtbase]>;
  def RV_Zvtofp8fmm : RISCVDraft<139, [RV_Zvtbase, RV_Zve32f]>;
}

def Extension : I32Enum<"Extension", "RISC-V ISA extension", extensions> {
  let cppNamespace = "::bir::riscv";
}
