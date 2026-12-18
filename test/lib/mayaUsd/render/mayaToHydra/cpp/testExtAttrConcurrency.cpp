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
//
// Concurrency regression test for the extension/dynamic attribute primvar cache of
// MayaHydraAdapter. Several worker threads read primvar names (GetPrimvarDescriptors) and
// values (Get) of one prim in parallel, as Hydra does during a sync, right after the cache
// has been dirtied, so that one reader rebuilds the cache while the others read it.
//
// Limits: a race is reliably detected under ThreadSanitizer, a use-after-free is caught
// under AddressSanitizer, and in plain builds detection is only probabilistic (a crash or a
// wrong value).
//
// The Python counterpart (testExtAttrConcurrency.py) creates the mesh and its dynamic
// attributes, and passes the shape path and the attribute count as positional arguments.
//

#include "testUtils.h"

#include <pxr/base/tf/token.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/tokens.h>

#include <maya/MGlobal.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace MayaHydra;

namespace {

constexpr int  kMaxRounds = 50;
constexpr auto kMaxDuration = std::chrono::seconds(2);
constexpr int  kNumReaders = 8;
constexpr int  kItersPerReader = 200;

const std::string kAttrPrefix = "mhTest_";

std::string AttrName(int i) { return kAttrPrefix + std::to_string(i); }

double ExpectedValue(int round, int i) { return 1000.0 * round + i + 1; }

// Records failures from worker threads; keeps the first message for the report.
class FailureLog
{
public:
    void Add(const std::string& msg)
    {
        if (_count.fetch_add(1) == 0) {
            std::lock_guard<std::mutex> lock(_mutex);
            _first = msg;
        }
    }
    int Count() const { return _count.load(); }
    std::string First() const
    {
        std::lock_guard<std::mutex> lock(_mutex);
        return _first;
    }

private:
    std::atomic<int>   _count { 0 };
    mutable std::mutex _mutex;
    std::string        _first;
};

void CheckPrimvarNames(
    const HdPrimvarsSchema&      primvars,
    const std::set<std::string>& expectedNames,
    FailureLog&                  failures)
{
    std::set<std::string> testNames;
    for (const TfToken& name : primvars.GetPrimvarNames()) {
        if (name.GetString().rfind(kAttrPrefix, 0) == 0) {
            testNames.insert(name.GetString());
        }
    }
    if (testNames != expectedNames) {
        failures.Add(
            "primvar names: expected " + std::to_string(expectedNames.size()) + " " + kAttrPrefix
            + "* names, got " + std::to_string(testNames.size()));
    }
}

void CheckPrimvarValue(const HdPrimvarsSchema& primvars, int round, int i, FailureLog& failures)
{
    const std::string name = AttrName(i);
    HdSampledDataSourceHandle valueDs = primvars.GetPrimvar(TfToken(name)).GetPrimvarValue();
    if (!valueDs) {
        failures.Add("primvar " + name + ": no value data source");
        return;
    }
    const VtValue value = valueDs->GetValue(0.0f);
    double        actual = 0.0;
    if (value.IsHolding<double>()) {
        actual = value.UncheckedGet<double>();
    } else if (value.IsHolding<float>()) {
        actual = value.UncheckedGet<float>();
    } else {
        failures.Add("primvar " + name + ": unexpected type " + value.GetTypeName());
        return;
    }
    if (actual != ExpectedValue(round, i)) {
        std::ostringstream msg;
        msg << "primvar " << name << ": expected " << ExpectedValue(round, i) << ", got "
            << actual;
        failures.Add(msg.str());
    }
}

} // namespace

// What: parallel reads of extension/dynamic attribute primvars while the cache is rebuilt.
// How: each round sets new values on the main thread, which dirties the cache, then worker
//      threads released together read primvar names and values of the mesh prim.
// Expect: every read sees exactly the expected names and the values set for the round.
TEST(ExtAttrConcurrency, ParallelPrimvarReadsAcrossRebuilds)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_EQ(argc, 2);
    const std::string shapeFull(argv[0]);
    const int         numAttrs = std::stoi(argv[1]);
    ASSERT_GT(numAttrs, 0);
    const std::string shapeNamePart = GetShapeNameFromFullPath(shapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    HdSceneIndexBaseRefPtr sceneIndexWithMesh
        = FindTerminalSceneIndexWithPrim(sceneIndices, shapeNamePart, HdPrimTypeTokens->mesh);
    ASSERT_TRUE(sceneIndexWithMesh)
        << "Mesh prim not found in any scene index (ensure MAYA_HYDRA_USE_MESH_ADAPTER=1)";

    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndexWithMesh);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    SceneIndexInspector inspector(mayaSceneIndex);
    PrimEntriesVector   foundPrims
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->mesh), 1);
    ASSERT_GE(foundPrims.size(), 1u) << "Mesh not found in MayaHydraSceneIndex";
    const SdfPath meshPrimPath = foundPrims.front().primPath;

    std::set<std::string> expectedNames;
    for (int i = 0; i < numAttrs; ++i) {
        expectedNames.insert(AttrName(i));
    }

    FailureLog failures;
    const auto start = std::chrono::steady_clock::now();
    int        round = 0;
    for (; round < kMaxRounds && std::chrono::steady_clock::now() - start < kMaxDuration;
         ++round) {
        // Main thread, no reader running: the attribute callbacks dirty the cache.
        std::string cmd;
        for (int i = 0; i < numAttrs; ++i) {
            cmd += "setAttr \"" + shapeFull + "." + AttrName(i) + "\" "
                + std::to_string(ExpectedValue(round, i)) + ";";
        }
        ASSERT_TRUE(MGlobal::executeCommand(cmd.c_str()));

        std::atomic<int>         ready { 0 };
        std::vector<std::thread> readers;
        readers.reserve(kNumReaders);
        for (int t = 0; t < kNumReaders; ++t) {
            readers.emplace_back([&, t]() {
                std::mt19937 rng(static_cast<unsigned>(round * kNumReaders + t));
                // Start barrier: maximize overlap between the rebuild and the reads.
                ready.fetch_add(1);
                while (ready.load() < kNumReaders) {
                    std::this_thread::yield();
                }
                for (int iter = 0; iter < kItersPerReader; ++iter) {
                    const HdSceneIndexPrim prim = mayaSceneIndex->GetPrim(meshPrimPath);
                    if (!prim.dataSource) {
                        failures.Add("mesh prim has no data source");
                        continue;
                    }
                    const HdPrimvarsSchema primvars
                        = HdPrimvarsSchema::GetFromParent(prim.dataSource);
                    if (rng() % 4 == 0) {
                        CheckPrimvarNames(primvars, expectedNames, failures);
                    } else {
                        CheckPrimvarValue(
                            primvars, round, static_cast<int>(rng() % numAttrs), failures);
                    }
                }
            });
        }
        for (auto& reader : readers) {
            reader.join();
        }
        if (failures.Count() > 0) {
            break;
        }
    }

    EXPECT_GT(round, 0);
    EXPECT_EQ(failures.Count(), 0) << "Round " << round << ", first failure: " << failures.First();
}
