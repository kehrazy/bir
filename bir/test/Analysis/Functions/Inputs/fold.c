typedef unsigned long word;

word fold(const word *items, word count, word seed) {
  word state = seed;
  for (word i = 0; i < count; ++i) {
    word item = items[i];
    if (item & 1)
      state = (state * 33) ^ item;
    else
      state += item >> 1;
  }
  return state;
}
