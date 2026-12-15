typedef unsigned long word;

word distance(word a, word b, word mask) {
  word diff = a - b;
  return (diff ^ mask) + ((a ^ b) >> 3);
}
