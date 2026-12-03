// Copyright 2026 Autodesk
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//

// Compiled into every coverage-instrumented module. Each Windows DLL carries
// its own copy of the LLVM profile runtime, whose counters are only written at
// DLL unload. The test harness ends Maya with TerminateProcess, which skips
// unloading, so the mayaHydraTesting -flushCoverage command first calls this
// exported function in every loaded module.
//
// The wrapper is needed because __llvm_profile_write_file() comes from the
// static clang_rt.profile library and is not exported, so GetProcAddress cannot
// find it. Each DLL's runtime copy only writes that DLL's own counters, so each
// DLL needs its own export. extern "C" keeps the exported name unmangled.

extern "C" int __llvm_profile_write_file(void);

extern "C" __declspec(dllexport) int mayaHydraFlushCoverage()
{
    return __llvm_profile_write_file();
}
