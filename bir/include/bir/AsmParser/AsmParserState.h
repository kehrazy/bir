//===- AsmParserState.h -----------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_ASMPARSER_ASMPARSERSTATE_H
#define BIR_ASMPARSER_ASMPARSERSTATE_H

#include "bir/IR/Attributes.h"
#include "bir/IR/Types.h"
#include "llvm/ADT/iterator.h"
#include "llvm/Support/SMLoc.h"
#include <cstddef>
#include <memory>

namespace bir {
class Block;
class Instruction;
using llvm::SMLoc;
using llvm::SMRange;

/// This class represents state from a parsed BIR textual format string. It is
/// useful for building additional analysis and language utilities on top of
/// textual BIR. This should generally not be used for traditional compilation.
class AsmParserState {
public:
  /// This class represents a definition within the source manager, containing
  /// its defining location and locations of any uses. SMDefinitions are only
  /// provided for entities that have uses within an input file, e.g. blocks
  /// and aliases.
  struct SMDefinition {
    SMDefinition() = default;
    SMDefinition(SMRange loc) : loc(loc) {}

    /// The source location of the definition.
    SMRange loc;
    /// The source location of all uses of the definition.
    SmallVector<SMRange> uses;
  };

  /// This class represents the information for an operation definition within
  /// an input file.
  struct OperationDefinition {
    OperationDefinition(Instruction *op, SMRange loc, SMLoc endLoc)
        : op(op), loc(loc), scopeLoc(loc.Start, endLoc) {}

    /// The operation representing this definition.
    Instruction *op;

    /// The source location for the operation, i.e. the location of its name.
    SMRange loc;

    /// The full source range of the operation definition, i.e. a range
    /// encompassing the start and end of the full operation definition.
    SMRange scopeLoc;
  };

  /// This class represents the information for a block definition within the
  /// input file.
  struct BlockDefinition {
    BlockDefinition(Block *block, SMRange loc = {})
        : block(block), definition(loc) {}

    /// The block representing this definition.
    Block *block;

    /// The source location for the block, i.e. the location of its name, and
    /// any uses it has.
    SMDefinition definition;
  };

  /// This class represents the information for an attribute alias definition
  /// within the input file.
  struct AttributeAliasDefinition {
    AttributeAliasDefinition(StringRef name, SMRange loc = {},
                             Attribute value = {})
        : name(name), definition(loc), value(value) {}

    /// The name of the attribute alias.
    StringRef name;

    /// The source location for the alias.
    SMDefinition definition;

    /// The value of the alias.
    Attribute value;
  };

  /// This class represents the information for type definition within the input
  /// file.
  struct TypeAliasDefinition {
    TypeAliasDefinition(StringRef name, SMRange loc, Type value)
        : name(name), definition(loc), value(value) {}

    /// The name of the attribute alias.
    StringRef name;

    /// The source location for the alias.
    SMDefinition definition;

    /// The value of the alias.
    Type value;
  };

  AsmParserState();
  ~AsmParserState();
  AsmParserState &operator=(AsmParserState &&other);

  //===--------------------------------------------------------------------===//
  // Access State
  //===--------------------------------------------------------------------===//

  using BlockDefIterator = llvm::pointee_iterator<
      ArrayRef<std::unique_ptr<BlockDefinition>>::iterator>;
  using OperationDefIterator = llvm::pointee_iterator<
      ArrayRef<std::unique_ptr<OperationDefinition>>::iterator>;
  using AttributeDefIterator = llvm::pointee_iterator<
      ArrayRef<std::unique_ptr<AttributeAliasDefinition>>::iterator>;
  using TypeDefIterator = llvm::pointee_iterator<
      ArrayRef<std::unique_ptr<TypeAliasDefinition>>::iterator>;

  /// Return a range of the BlockDefinitions held by the current parser state.
  llvm::iterator_range<BlockDefIterator> getBlockDefs() const;

  /// Return the definition for the given block, or nullptr if the given
  /// block does not have a definition.
  const BlockDefinition *getBlockDef(Block *block) const;

  /// Return a range of the OperationDefinitions held by the current parser
  /// state.
  llvm::iterator_range<OperationDefIterator> getOpDefs() const;

  /// Return the definition for the given operation, or nullptr if the given
  /// operation does not have a definition.
  const OperationDefinition *getOpDef(Instruction *op) const;

  /// Return a range of the AttributeAliasDefinitions held by the current parser
  /// state.
  llvm::iterator_range<AttributeDefIterator> getAttributeAliasDefs() const;

  /// Return the definition for the given attribute alias, or nullptr if the
  /// given alias does not have a definition.
  const AttributeAliasDefinition *getAttributeAliasDef(StringRef name) const;

  /// Return a range of the TypeAliasDefinitions held by the current parser
  /// state.
  llvm::iterator_range<TypeDefIterator> getTypeAliasDefs() const;

  /// Return the definition for the given type alias, or nullptr if the given
  /// alias does not have a definition.
  const TypeAliasDefinition *getTypeAliasDef(StringRef name) const;

  //===--------------------------------------------------------------------===//
  // Populate State
  //===--------------------------------------------------------------------===//

  /// Record a complete operation definition.
  void finalizeOperationDefinition(Instruction *op, SMRange nameLoc,
                                   SMLoc endLoc);

  /// Add a definition of the given entity.
  void addDefinition(Block *block, SMRange location);
  void addAttrAliasDefinition(StringRef name, SMRange location,
                              Attribute value);
  void addTypeAliasDefinition(StringRef name, SMRange location, Type value);

  void addUses(Block *block, ArrayRef<SMRange> locations);
  void addAttrAliasUses(StringRef name, SMRange locations);
  void addTypeAliasUses(StringRef name, SMRange locations);

private:
  struct Impl;

  /// A pointer to the internal implementation of this class.
  std::unique_ptr<Impl> impl;
};
} // namespace bir

#endif // BIR_ASMPARSER_ASMPARSERSTATE_H
