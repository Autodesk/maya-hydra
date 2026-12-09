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
#include <pxr/usd/usdLux/tokens.h>

PXR_NAMESPACE_OPEN_SCOPE

/**
 * \brief MayaHydraAreaLightAdapter is used to handle the translation from a Maya area light to
 * hydra.
 */
class MayaHydraAreaLightAdapter : public MayaHydraLightAdapter
{
public:
    MayaHydraAreaLightAdapter(MayaHydraSceneIndex* mayaHydraSceneIndex, const MDagPath& dag)
        : MayaHydraLightAdapter(mayaHydraSceneIndex, dag)
    {
    }

    void _CalculateLightParams(GlfSimpleLight& light) override { light.SetSpotCutoff(90.0f); }

    const TfToken& LightType() const override { return HdPrimTypeTokens->rectLight; }

    TfTokenVector GetLightParamNames() const override
    {
        TfTokenVector names = MayaHydraLightAdapter::GetLightParamNames();
        names.insert(
            names.end(),
            { HdLightTokens->width,
              UsdLuxTokens->inputsWidth,
              HdLightTokens->height,
              UsdLuxTokens->inputsHeight });
        return names;
    }

    VtValue GetLightParamValue(const TfToken& paramName) override
    {
        TF_DEBUG(MAYAHYDRALIB_ADAPTER_GET_LIGHT_PARAM_VALUE)
            .Msg(
                "Called MayaHydraAreaLightAdapter::GetLightParamValue(%s) - %s\n",
                paramName.GetText(),
                GetDagPath().partialPathName().asChar());

        MayaHydra::DgAccessLock dgLock;

        // A Maya area light is a 2x2 quad resized by scaling its transform. As UsdLux
        // specifies, the renderer applies the transform's scale, so only the unscaled size is
        // reported. Storm ignores the transform's scale when it weights unnormalized lights by
        // area, so it gets the scale baked into the size.
        const bool isWidth
            = (paramName == HdLightTokens->width) || (paramName == UsdLuxTokens->inputsWidth);
        const bool isHeight
            = (paramName == HdLightTokens->height) || (paramName == UsdLuxTokens->inputsHeight);
        if (isWidth || isHeight) {
            constexpr float unscaled = 2.0f;
            if (!GetMayaHydraSceneIndex()->IsHdSt()) {
                return VtValue(unscaled);
            }
            double                      scale[3] = { 1.0, 1.0, 1.0 };
            const MTransformationMatrix modelMatrix(GetDagPath().inclusiveMatrix());
            modelMatrix.getScale(scale, MSpace::kWorld);
            return VtValue(float(unscaled * scale[isWidth ? 0 : 1]));
        } else if (
            (paramName == HdLightTokens->intensity)
            || (paramName == UsdLuxTokens->inputsIntensity)) {
            // Override intensity to match VP2
            MStatus           status;
            MFnDependencyNode lightDepNode(GetNode(), &status);
            if (status == MS::kSuccess) {
                MPlug intensityPlug = lightDepNode.findPlug("intensity", true);
                if (!intensityPlug.isNull()) {
                    float overidenIntensity = intensityPlug.asFloat();
                    if (GetMayaHydraSceneIndex()->IsHdSt()) {
                        overidenIntensity /= M_PI; // For Storm only
                    }
                    return VtValue(overidenIntensity);
                }
            }
        } else if (
            GetMayaHydraSceneIndex()->IsHdSt() //Storm will use shadow maps
            &&(
                (paramName == HdLightTokens->shadowEnable)  || 
                (paramName == HdLightTokens->hasShadow)     || 
                (paramName == UsdLuxTokens->inputsShadowEnable) 
              )
            ) 
        {
            // From a comment in OpenUSD : Shadow maps are supported only for SimpleLights and
            // DistantLights
            // https://github.com/PixarAnimationStudios/OpenUSD/blob/8843f3b7b334bbcd8df014e63d1b8fad24fc6b6e/pxr/imaging/hdx/shadowTask.cpp#L117
            return VtValue(false); // No shadows for Storm with lights of type HdPrimTypeTokens->rectLight
        }

        return MayaHydraLightAdapter::GetLightParamValue(paramName);
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    TfType::Define<MayaHydraAreaLightAdapter, TfType::Bases<MayaHydraLightAdapter>>();
}

TF_REGISTRY_FUNCTION_WITH_TAG(MayaHydraAdapterRegistry, areaLight)
{
    MayaHydraAdapterRegistry::RegisterLightAdapter(
        TfToken("areaLight"),
        [](MayaHydraSceneIndex* mayaHydraSceneIndex,
           const MDagPath&      dag) -> MayaHydraLightAdapterPtr {
            return MayaHydraLightAdapterPtr(
                new MayaHydraAreaLightAdapter(mayaHydraSceneIndex, dag));
        });
}

PXR_NAMESPACE_CLOSE_SCOPE