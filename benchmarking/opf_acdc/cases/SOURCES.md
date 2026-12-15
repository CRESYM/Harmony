# Sources of the cases

| File | Source |
|---|---|
| `case9.m` | MATPOWER `case9` (the copy of `bindings/python/tests/data/case9.m`) |
| `case9_acdc.m` | `bindings/python/tests/data/case9_acdc.m` (MATPOWER `case9` with a three-terminal DC grid) with the `%column_names%` markers, `mpc.dcpol` and the columns `droop` to `Qacmin` that PowerModelsACDC needs (no droop, P limits ±100 MW, Q limits ±50 Mvar) |
| `case5_acdc.m`, `case39_acdc.m`, `case24_3zones_acdc.m` | test data of PowerModelsACDC 0.10.2 (`test/data`), unchanged; license below |
| `case300.m` | MATPOWER `case300` (IEEE 300-bus test case, converted by MATPOWER from the IEEE Common Data Format file of the Power Systems Test Case Archive, https://labs.ece.uw.edu/pstca/), unchanged. The BSD 3-Clause license of MATPOWER does not cover its case files (MATPOWER `LICENSE`: the data are included with permission or converted from a public source); this file is converted from the public archive named here |
| `case2869pegase.m` | MATPOWER `case2869pegase` (part of the European high-voltage network, fictitious data of the PEGASE project; 2869 buses, 510 generators, 4582 branches), unchanged. Copyright (c) 2015, 2016 by Cédric Josz, Stéphane Fliscounakis, Jean Maeght and Patrick Panciatici; licensed under the Creative Commons Attribution 4.0 International license (the notice and the two references to cite are in the header of the file) |

## License of the PowerModelsACDC test data

BSD 3-Clause License

Copyright (c) 2017, frederikgeth, hakanergun
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright notice, this
  list of conditions and the following disclaimer.

* Redistributions in binary form must reproduce the above copyright notice,
  this list of conditions and the following disclaimer in the documentation
  and/or other materials provided with the distribution.

* Neither the name of the copyright holder nor the names of its
  contributors may be used to endorse or promote products derived from
  this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
