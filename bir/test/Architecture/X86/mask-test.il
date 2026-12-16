(trunc(load(k1)) : i8 & trunc(load(k2)) : i8 {flags = #x86.mask_test_flags})
dl = zext(((trunc(load(k1)) : i8 & trunc(load(k2)) : i8 {flags = #x86.mask_test_flags})) == trunc(load(k2)) : i8) : i8
bl = zext(((trunc(load(k1)) : i8 & trunc(load(k2)) : i8 {flags = #x86.mask_test_flags})) == 0) : i8
(trunc(load(k2)) : i16 | trunc(load(k3)) : i16 {flags = #x86.mask_test_flags})
cl = zext(((trunc(load(k2)) : i16 | trunc(load(k3)) : i16 {flags = #x86.mask_test_flags})) == -1) : i8
cl = zext(0 : i1) : i8
(trunc(load(k4)) : i32 & trunc(load(k5)) : i32 {flags = #x86.mask_test_flags})
(load(k6) | load(k2) {flags = #x86.mask_test_flags})
(trunc(load(k1)) : i8 | trunc(load(k2)) : i8 {flags = #x86.mask_test_flags})
(load(k1) & load(k2) {flags = #x86.mask_test_flags})
