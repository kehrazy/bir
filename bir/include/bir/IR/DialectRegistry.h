//===- DialectRegistry.h - BIR dialect and architecture registration *- C++
//-*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_DIALECTREGISTRY_H
#define BIR_IR_DIALECTREGISTRY_H

#include "bir/IR/Architecture.h"
#include "bir/IR/OpImplementation.h"
#include "llvm/ADT/StringMap.h"
#include <functional>
#include <tuple>

namespace bir {
/// The operations and assembly syntax available in a context. Architecture
/// factories capture the selected configuration and allocate state per context.
class DialectRegistry {
public:
  template <typename T, typename... Args>
  void addArchitecture(Args &&...args) {
    architectures.emplace_back([params = std::make_tuple(std::forward<Args>(
                                    args)...)](BIRContext *ctx) {
      return std::apply(
          [ctx](const auto &...args) {
            return ctx->getOrLoadArchitecture<T>(args...);
          },
          params);
    });
  }

  /// Instantiate the single architecture selected by an instruction tool.
  Architecture *loadArchitecture(BIRContext *context) const {
    assert(architectures.size() == 1 && "expected a single architecture");
    return architectures.front()(context);
  }

  template <typename... Interfaces>
  void addInterfaces() {
    (interfaces.push_back(
         [](BIRContext *context) -> const OpAsmDialectInterface * {
           return cast<Interfaces>(context->own<Interfaces>());
         }),
     ...);
  }

  template <typename... Ops>
  void addOperations() {
    (operations.push_back(&InstructionName::get<Ops>), ...);
  }

  template <typename... Ts>
  void addAttributes() {
    (attributes.try_emplace(Ts::name, &parse<Ts, Attribute, Type>), ...);
  }
  template <typename... Ts>
  void addTypes() {
    (types.try_emplace(Ts::name, &parse<Ts, Type>), ...);
  }

  /// Hooks for the flag lists in a custom operation dictionary. Each dialect
  /// maps its bare names to the same attributes used by generic assembly.
  struct FlagAssembly {
    Attribute (*lookup)(BIRContext *, StringRef);
    Attribute (*build)(BIRContext *, ArrayRef<Attribute>, ArrayRef<Attribute>,
                       ArrayRef<Attribute>, bool);
  };
  template <typename T>
  void addFlagAssembly(StringRef name) {
    flagAssembly.try_emplace(
        name, FlagAssembly{
                  &T::lookupFlag,
                  [](BIRContext *ctx, ArrayRef<Attribute> read,
                     ArrayRef<Attribute> written, ArrayRef<Attribute> undefined,
                     bool conditional) -> Attribute {
                    return T::get(ctx, read, written, undefined, conditional);
                  }});
  }

  using AttributeParser = Attribute (*)(AsmParser &, Type);
  using TypeParser = Type (*)(AsmParser &);
  AttributeParser getAttributeParser(StringRef name) const {
    return attributes.lookup(name);
  }
  TypeParser getTypeParser(StringRef name) const { return types.lookup(name); }

private:
  friend class ParserConfig;
  template <typename T, typename... Args>
  using has_parse =
      decltype(T::parse(std::declval<AsmParser &>(), std::declval<Args>()...));

  template <typename T, typename Base, typename... Args>
  static Base parse(AsmParser &parser, Args... args) {
    if constexpr (llvm::is_detected<has_parse, T, Args...>::value)
      return T::parse(parser, args...);
    else
      return T::get(parser.getContext());
  }

  llvm::StringMap<FlagAssembly> flagAssembly;
  llvm::StringMap<AttributeParser> attributes;
  llvm::StringMap<TypeParser> types;

  SmallVector<const OpAsmDialectInterface *(*)(BIRContext *)> interfaces;
  SmallVector<InstructionName (*)(BIRContext *)> operations;
  SmallVector<std::function<Architecture *(BIRContext *)>> architectures;
};
} // namespace bir

#endif // BIR_IR_DIALECTREGISTRY_H
