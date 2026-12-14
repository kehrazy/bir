//===- IRMapping.h - IR mappings --------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef BIR_IR_IRMAPPING_H
#define BIR_IR_IRMAPPING_H

#include "bir/IR/Value.h"
#include "llvm/ADT/DenseMap.h"

namespace bir {
class Block;
/// Maps values, blocks and instructions while cloning IR. For an unmapped key,
/// `lookupOrNull` returns null, `lookupOrDefault` returns the key itself
/// and `lookup` asserts.
class IRMapping {
public:
  /// Inserts a new mapping for 'from' to 'to'. If there is an existing mapping,
  /// it is overwritten.
  void map(Block *from, Block *to) { blockMap[from] = to; }
  void map(Value from, Value to) { valueMap[from] = to; }
  void map(Instruction *from, Instruction *to) { instructionMap[from] = to; }

  template <
      typename S, typename T,
      std::enable_if_t<!std::is_assignable_v<Value, S> &&
                       !std::is_assignable_v<Block *, S> &&
                       !std::is_assignable_v<Instruction *, S>> * = nullptr>
  void map(S &&from, T &&to) {
    for (auto [fromValue, toValue] : llvm::zip(from, to))
      map(fromValue, toValue);
  }

  /// Erases a mapping for 'from'.
  template <typename T>
  void erase(T from) {
    getMap<T>().erase(from);
  }

  /// Checks to see if a mapping for 'from' exists.
  template <typename T>
  bool contains(T from) const {
    return getMap<T>().count(from);
  }

  /// Lookup a mapped value within the map. If a mapping for the provided value
  /// does not exist then return nullptr.
  template <typename T>
  auto lookupOrNull(T from) const {
    return lookupOrValue(from, T(nullptr));
  }

  /// Lookup a mapped value within the map. If a mapping for the provided value
  /// does not exist then return the provided value.
  template <typename T>
  auto lookupOrDefault(T from) const {
    return lookupOrValue(from, from);
  }

  /// Lookup a mapped value within the map. This asserts the provided value
  /// exists within the map.
  template <typename T>
  auto lookup(T from) const {
    auto result = lookupOrNull(from);
    assert(result && "expected 'from' to be contained within the map");
    return result;
  }

  /// Clears all mappings held by the mapper.
  void clear() {
    valueMap.clear();
    blockMap.clear();
    instructionMap.clear();
  }

  /// Return the held value mapping.
  const llvm::DenseMap<Value, Value> &getValueMap() const { return valueMap; }

  const llvm::DenseMap<Block *, Block *> &getBlockMap() const {
    return blockMap;
  }

  /// Return the held instruction mapping.
  const llvm::DenseMap<Instruction *, Instruction *> &
  getInstructionMap() const {
    return instructionMap;
  }

private:
  /// Return the map for the given value type.
  template <typename T>
  auto &getMap() const {
    if constexpr (std::is_convertible_v<T, Block *>)
      return const_cast<llvm::DenseMap<Block *, Block *> &>(blockMap);
    else if constexpr (std::is_convertible_v<T, Instruction *>)
      return const_cast<llvm::DenseMap<Instruction *, Instruction *> &>(
          instructionMap);
    else
      return const_cast<llvm::DenseMap<Value, Value> &>(valueMap);
  }

  /// Utility lookupOrValue that looks up an existing key or returns the
  /// provided value.
  template <typename T>
  auto lookupOrValue(T from, T value) const {
    auto &map = getMap<T>();
    auto it = map.find(from);
    return it != map.end() ? it->second : value;
  }

  llvm::DenseMap<Value, Value> valueMap;
  llvm::DenseMap<Block *, Block *> blockMap;
  llvm::DenseMap<Instruction *, Instruction *> instructionMap;
};
} // namespace bir

#endif // BIR_IR_IRMAPPING_H
