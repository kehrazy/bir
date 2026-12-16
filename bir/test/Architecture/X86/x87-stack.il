parallel_store(st0, ftag0, st5, ftag5, fc1) = (load(st5), load(ftag5), load(st0), load(ftag0), 0 : i1)
parallel_store(st0, ftag0, fc1) = (load(st0), load(ftag0), 0 : i1)
ftag4 = -1
parallel_store(ftag3, ftag0, ftop) = (-1 : i2, -1 : i2, load(ftop) + 1)
parallel_store(ftag0, ftop) = (-1 : i2, load(ftop) + 1)
