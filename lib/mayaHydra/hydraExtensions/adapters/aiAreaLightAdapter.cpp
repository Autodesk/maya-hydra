//
// Copyright 2024 Autodesk, Inc. All rights reserved.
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
#include <mayaHydraLib/adapters/dagAdapter.h>
#include <mayaHydraLib/adapters/lightAdapter.h>
#include <mayaHydraLib/adapters/mayaAttrs.h>
#include <mayaHydraLib/sceneIndex/mayaHydraSceneIndex.h>

#include <pxr/base/tf/type.h>
#include <pxr/imaging/hd/light.h>
#include <pxr/usd/usdLux/tokens.h>

#include <maya/MFnDependencyNode.h>
#include <maya/MPlug.h>
#include <maya/MTransformationMatrix.h>

#include <algorithm>
#include <cmath>

PXR_NAMESPACE_OPEN_SCOPE

namespace {
const TfToken kShadowResolutionToken("shadow:resolution");
const TfToken kShadowResolutionInputToken("inputs:shadow:resolution");
} // namespace

/**
 * \brief MayaHydraAiAreaLightAdapter is used to handle the translation from a Maya area light to
 * hydra.
 */
class MayaHydraAiAreaLightAdapter : public MayaHydraLightAdapter
{
public:
    MayaHydraAiAreaLightAdapter(MayaHydraSceneIndex* mayaHydraSceneIndex, const MDagPath& dag)
        : MayaHydraLightAdapter(mayaHydraSceneIndex, dag)
    {
    }

    const TfToken& LightType() const override
    {
        MayaHydra::DgAccessLock dgLock;

        const MString primitiveType = _PrimitiveType();
        if (primitiveType == "disk") {
            return HdPrimTypeTokens->diskLight;
        } else if (primitiveType == "cylinder") {
            return HdPrimTypeTokens->cylinderLight;
        }
        return HdPrimTypeTokens->rectLight;
    }

    TfTokenVector GetLightParamNames() const override
    {
        TfTokenVector names = MayaHydraLightAdapter::GetLightParamNames();
        names.insert(
            names.end(),
            { HdLightTokens->width,
              UsdLuxTokens->inputsWidth,
              HdLightTokens->height,
              UsdLuxTokens->inputsHeight,
              HdLightTokens->radius,
              UsdLuxTokens->inputsRadius,
              HdLightTokens->length,
              UsdLuxTokens->inputsLength });
        return names;
    }

    VtValue GetLightParamValue(const TfToken& paramName) override
    {
        TF_DEBUG(MAYAHYDRALIB_ADAPTER_GET_LIGHT_PARAM_VALUE)
            .Msg(
                "Called MayaHydraAiAreaLightAdapter::GetLightParamValue(%s) - %s\n",
                paramName.GetText(),
                GetDagPath().partialPathName().asChar());

        // The aiAreaLight has no width/height/radius/length attributes: its shape is Arnold's
        // unit shape (a 2x2 quad, a radius-1 disk, a radius-1 cylinder of length 2) resized by
        // the transform. As UsdLux specifies, the renderer applies the transform's scale, so
        // only the unscaled size is reported. Storm ignores the transform's scale when it
        // weights unnormalized lights by area, so it gets the scale baked into the size.
        const bool isWidth
            = (paramName == HdLightTokens->width) || (paramName == UsdLuxTokens->inputsWidth);
        const bool isHeight
            = (paramName == HdLightTokens->height) || (paramName == UsdLuxTokens->inputsHeight);
        const bool isLength
            = (paramName == HdLightTokens->length) || (paramName == UsdLuxTokens->inputsLength);
        const bool isRadius
            = (paramName == HdLightTokens->radius) || (paramName == UsdLuxTokens->inputsRadius);
        if (isWidth || isHeight || isLength || isRadius) {
            const float unscaled = isRadius ? 1.0f : 2.0f;
            if (!GetMayaHydraSceneIndex()->IsHdSt()) {
                return VtValue(unscaled);
            }
            MayaHydra::DgAccessLock dgLock;
            double                  s[3] = { 1.0, 1.0, 1.0 };
            MTransformationMatrix(GetDagPath().inclusiveMatrix()).getScale(s, MSpace::kWorld);
            double scale = 1.0;
            if (isWidth) {
                scale = s[0];
            } else if (isHeight) {
                scale = s[1];
            } else if (isLength) {
                scale = s[1]; // Arnold's cylinder runs along Maya Y.
            } else if (_PrimitiveType() == "cylinder") {
                scale = std::sqrt(s[0] * s[2]);
            } else {
                scale = std::sqrt(s[0] * s[1]);
            }
            return VtValue(float(unscaled * scale));
        } else if (
            (paramName == kShadowResolutionToken) || (paramName == kShadowResolutionInputToken)) {
            // The aiAreaLight has no shadow-map resolution control.
            constexpr int defaultResolution = 1024;
            const int     maxResolution
                = GetMayaHydraSceneIndex()->GetParams().maximumShadowMapResolution;
            return VtValue(
                maxResolution > 0 ? std::min(defaultResolution, maxResolution)
                                  : defaultResolution);
        } else if (
            GetMayaHydraSceneIndex()->IsHdSt() //Storm will use shadow maps
            &&(
                (paramName == HdLightTokens->shadowEnable)  || 
                (paramName == HdLightTokens->hasShadow)     || 
                (paramName == UsdLuxTokens->inputsShadowEnable)
              )
            ){
            // From a comment in OpenUSD : Shadow maps are supported only for SimpleLights and
            // DistantLights
            // https://github.com/PixarAnimationStudios/OpenUSD/blob/8843f3b7b334bbcd8df014e63d1b8fad24fc6b6e/pxr/imaging/hdx/shadowTask.cpp#L117
            return VtValue(false); // No shadows for Storm with aiAreaLight
        } else if (
            (paramName == HdLightTokens->shadowEnable) || (paramName == HdLightTokens->hasShadow)
            || (paramName == UsdLuxTokens->inputsShadowEnable)) {
            // The aiAreaLight has none of Maya's shadow attributes; its "Cast Shadows"
            // checkbox is aiCastShadows, which Arnold defaults to on.
            MayaHydra::DgAccessLock dgLock;
            MFnDependencyNode       depNode(GetNode());
            const MPlug             plug = depNode.findPlug("aiCastShadows", true);
            return VtValue(plug.isNull() || plug.asBool());
        }

        return MayaHydraLightAdapter::GetLightParamValue(paramName);
    }

    bool OnShapeAttributeChanged(const MPlug& plug) override
    {
        if (plug.partialName() == MString("ai_translator")) {
            RemovePrim();
            Populate();
            InvalidateTransform();
            return true;
        }
        return MayaHydraLightAdapter::OnShapeAttributeChanged(plug);
    }

protected:
    GfMatrix4d _ComputeTransform() const override
    {
        const GfMatrix4d mayaTransform = MayaHydraLightAdapter::_ComputeTransform();
        if (_PrimitiveType() != "cylinder") {
            return mayaTransform;
        }
        // Arnold's cylinder runs along local Y; a UsdLux cylinder runs along local X.
        // Map UsdLux X, Y, Z onto Maya Y, Z, X (a rotation, determinant +1).
        // clang-format off
        static const GfMatrix4d usdLuxToArnoldCylinder(
            0.0, 1.0, 0.0, 0.0,
            0.0, 0.0, 1.0, 0.0,
            1.0, 0.0, 0.0, 0.0,
            0.0, 0.0, 0.0, 1.0);
        // clang-format on
        return usdLuxToArnoldCylinder * mayaTransform;
    }

private:
    // Callers hold the DG lock. An unset translator is a quad.
    MString _PrimitiveType() const
    {
        MStatus           status;
        MFnDependencyNode depNode(GetNode(), &status);
        if (!status) {
            return "quad";
        }
        const MPlug plug = depNode.findPlug("aiTranslator", true);
        const MString primitiveType = plug.isNull() ? MString() : plug.asString();
        return primitiveType.length() == 0 ? MString("quad") : primitiveType;
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    TfType::Define<MayaHydraAiAreaLightAdapter, TfType::Bases<MayaHydraLightAdapter>>();
}

TF_REGISTRY_FUNCTION_WITH_TAG(MayaHydraAdapterRegistry, aiAreaLightMayaHydra)
{
    MayaHydraAdapterRegistry::RegisterLightAdapter(
        TfToken("aiAreaLight"),
        [](MayaHydraSceneIndex* mayaHydraSceneIndex,
           const MDagPath&      dag) -> MayaHydraLightAdapterPtr {
            return MayaHydraLightAdapterPtr(
                new MayaHydraAiAreaLightAdapter(mayaHydraSceneIndex, dag));
        });
}

PXR_NAMESPACE_CLOSE_SCOPE