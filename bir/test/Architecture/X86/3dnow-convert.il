mm0 = bitcast(sitofp(trunc(bitcast(load(mm1)) : vector<2xi32>) : vector<2xi16>) : vector<2xf32>) : i64
mm2 = bitcast(sitofp(load([load(rax)] : vector<2xi32>), -1 : i2) : vector<2xf32>) : i64
mm4 = bitcast(sext(fptosi_sat(bitcast(load(mm5)) : vector<2xf32>) : vector<2xi16>) : vector<2xi32>) : i64
mm6 = bitcast(fptosi_sat(load([load(rax)] : vector<2xf32>)) : vector<2xi32>) : i64
