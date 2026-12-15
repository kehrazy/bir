// RUN: bir-tblgen -gen-enum-decls %s | FileCheck %s --check-prefix=DECL
// RUN: bir-tblgen -gen-enum-defs %s | FileCheck %s --check-prefix=DEF

include "mlir/IR/EnumAttr.td"

def NoAccess : I32BitEnumAttrCaseNone<"None", "none">;
def Read : I32BitEnumAttrCaseBit<"Read", 0, "read">;
def Write : I32BitEnumAttrCaseBit<"Write", 1, "write">;
def ReadWrite : I32BitEnumAttrCaseGroup<"ReadWrite", [Read, Write], "rw">;
// DECL-LABEL: class AccessAttr : public ::bir::IntegerAttr
// DECL: static bool classof(::bir::Attribute attr);

// DEF-LABEL: std::string stringifyAccess(
// DEF: strs.push_back("rw");
// DEF-NEXT: val &= ~static_cast<uint32_t>(3);
// DEF: strs.push_back("read");
// DEF: strs.push_back("write");
// DEF-LABEL: bool AccessAttr::classof(
// DEF: integer.getType().getWidth() == 32
// DEF: symbolizeAccess(integer.getValue().getZExtValue()).has_value()
def Access : I32BitEnumAttr<"Access", "access rights",
                            [NoAccess, Read, Write, ReadWrite]> {
  let printBitEnumPrimaryGroups = 1;
}

// DECL-LABEL: enum class Width : uint64_t
// DECL: _32Bit = 32,
// DECL: class WidthAttr : public ::bir::IntegerAttr

// DEF-LABEL: bool WidthAttr::classof(
// DEF: integer.getType().getWidth() == 64
// DEF-LABEL: WidthAttr WidthAttr::get(
// DEF: ::bir::IntegerType::get(context, 64)
// DEF: ::bir::IntegerAttr::get(intType, static_cast<uint64_t>(val))
// DEF-LABEL: Width WidthAttr::getValue() const
// DEF: static_cast<Width>(::bir::IntegerAttr::getValue().getZExtValue())
def Width : I64EnumAttr<"Width", "word size", [
    I64EnumAttrCase<"32Bit", 32, "word">,
    I64EnumAttrCase<"64Bit", 64, "double-word">
  ]>;
