typedef unsigned long word;

// Each row ends with a sentinel. Return its row when a match is found.
word locate(const word *items, word rows, word wanted) {
  for (word row = 0; row < rows; ++row) {
    while (*items != 0) {
      if (*items == wanted)
        return row;
      ++items;
    }
    ++items;
  }
  return rows;
}
