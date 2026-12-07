//
// Copyright 2019 Luma Pictures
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
#include <mayaHydraLib/adapters/adapterDebugCodes.h>
#include <mayaHydraLib/adapters/adapterRegistry.h>
#include <mayaHydraLib/adapters/lightAdapter.h>
#include <mayaHydraLib/sceneIndex/mayaHydraSceneIndex.h>

#include <pxr/base/tf/type.h>
#include <pxr/imaging/hd/light.h>
#include <pxr/pxr.h>
#include <pxr/usd/usdLux/tokens.h>

#include <memory>

PXR_NAMESPACE_OPEN_SCOPE

/**
 * \brief MayaHydraPointLightAdapter is used to handle the translation from a Maya point light to
 * hydra.
 */
class MayaHydraPointLightAdapter : public MayaHydraLightAdapter
{
public:
    MayaHydraPointLightAdapter(MayaHydraSceneIndex* mayaHydraSceneIndex, const MDagPath& dag)
        : MayaHydraLightAdapter(mayaHydraSceneIndex, dag)
    {
    }

    const TfToken& LightType() const override
    {
        if (GetMayaHydraSceneIndex()->IsHdSt()) {
            return HdPrimTypeTokens->simpleLight;
        } else {
            return HdPrimTypeTokens->sphereLight;
        }
    }

    TfTokenVector GetLightParamNames() const override
    {
        TfTokenVector names = MayaHydraLightAdapter::GetLightParamNames();
        names.insert(
            names.end(),
            { HdLightTokens->radius, UsdLuxTokens->inputsRadius, UsdLuxTokens->treatAsPoint });
        return names;
    }

    VtValue GetLightParamValue(const TfToken& paramName) override
    {
        TF_DEBUG(MAYAHYDRALIB_ADAPTER_GET_LIGHT_PARAM_VALUE)
            .Msg(
                "Called MayaHydraPointLightAdapter::GetLightParamValue(%s) - %s\n",
                paramName.GetText(),
                GetDagPath().partialPathName().asChar());

        // Arnold's aiRadius turns the point light into a sphere light. Without it (or at 0),
        // keep a small default radius and treat the light as a true point.
        if ((paramName == HdLightTokens->radius) || (paramName == UsdLuxTokens->inputsRadius)) {
            constexpr float defaultRadius = 0.01f;
            const float     radius = GetMayaLightParams().radius;
            return VtValue(radius > 0.0f ? radius : defaultRadius);
        } else if (paramName == UsdLuxTokens->treatAsPoint) {
            return VtValue(GetMayaLightParams().radius <= 0.0f);
        }

        return MayaHydraLightAdapter::GetLightParamValue(paramName);
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    TfType::Define<MayaHydraPointLightAdapter, TfType::Bases<MayaHydraLightAdapter>>();
}

TF_REGISTRY_FUNCTION_WITH_TAG(MayaHydraAdapterRegistry, pointLight)
{
    MayaHydraAdapterRegistry::RegisterLightAdapter(
        TfToken("pointLight"),
        [](MayaHydraSceneIndex* mayaHydraSceneIndex,
           const MDagPath&      dag) -> MayaHydraLightAdapterPtr {
            return MayaHydraLightAdapterPtr(
                new MayaHydraPointLightAdapter(mayaHydraSceneIndex, dag));
        });
}

PXR_NAMESPACE_CLOSE_SCOPE