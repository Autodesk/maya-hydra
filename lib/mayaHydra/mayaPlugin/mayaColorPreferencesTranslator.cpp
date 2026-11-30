// Copyright 2023 Autodesk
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

#include "mayaColorPreferencesTranslator.h"

#include <mayaHydraLib/mayaUtils.h>
#include <mayaHydraLib/mixedUtils.h>

#include <maya/MEventMessage.h>

#include <flowViewport/colorPreferences/fvpColorChanged.h>
#include <flowViewport/colorPreferences/fvpColorPreferencesTokens.h>

namespace {
std::shared_ptr<MAYAHYDRA_NS_DEF::MayaColorPreferencesTranslator> instance;
} // namespace

namespace MAYAHYDRA_NS_DEF {

MayaColorPreferencesTranslator& MayaColorPreferencesTranslator::getInstance()
{
    if (!instance) {
        instance
            = std::shared_ptr<MayaColorPreferencesTranslator>(new MayaColorPreferencesTranslator());
    }
    return *instance;
}

void MayaColorPreferencesTranslator::deleteInstance()
{
    if (instance) {
        instance.reset();
    }
}

MayaColorPreferencesTranslator::MayaColorPreferencesTranslator()
{
    _callbackIds.append(MEventMessage::addEventCallback(
        "ColorIndexChanged", MayaColorPreferencesTranslator::onPreferencesChanged, this));
    _callbackIds.append(MEventMessage::addEventCallback(
        "DisplayColorChanged", MayaColorPreferencesTranslator::onPreferencesChanged, this));
    _callbackIds.append(MEventMessage::addEventCallback(
        "DisplayRGBColorChanged", MayaColorPreferencesTranslator::onPreferencesChanged, this));
    if (!syncPreferences()) {
        // Maya can load this plug-in before its color preferences are available. Retry from
        // Maya's main-thread idle event rather than leaving Flow Viewport without a translator.
        _idleCallbackId
            = MEventMessage::addEventCallback("idle", MayaColorPreferencesTranslator::onIdle, this);
    }
}

MayaColorPreferencesTranslator::~MayaColorPreferencesTranslator()
{
    MMessage::removeCallbacks(_callbackIds);
    if (_idleCallbackId != 0) {
        MMessage::removeCallback(_idleCallbackId);
    }
}

bool MayaColorPreferencesTranslator::trackRGBAColor(
    const std::string&     mayaColorName,
    const PXR_NS::TfToken& fvpColorToken)
{
    PXR_NS::GfVec4f color;
    if (!getRGBAColorPreferenceValue(mayaColorName, color)) {
        return false;
    }

    const auto [it, inserted]
        = _rgbaColorsCache.emplace(fvpColorToken, MayaRGBAColor { mayaColorName, color });
    if (color != it->second.color) {
        notify(Fvp::ColorChanged(fvpColorToken, it->second.color, color));
        it->second.color = color;
    }
    return true;
}

bool MayaColorPreferencesTranslator::trackIndexedColor(
    const std::string&     mayaColorName,
    const std::string&     colorTableName,
    const PXR_NS::TfToken& fvpColorToken)
{
    PXR_NS::GfVec4f color;
    if (!getIndexedColorPreferenceValue(mayaColorName, colorTableName, color)) {
        return false;
    }

    const auto [it, inserted] = _indexedColorsCache.emplace(
        fvpColorToken, MayaIndexedColor { mayaColorName, colorTableName, color });
    if (color != it->second.color) {
        notify(Fvp::ColorChanged(fvpColorToken, it->second.color, color));
        it->second.color = color;
    }
    return true;
}

void MayaColorPreferencesTranslator::onPreferencesChanged(void* clientData)
{
    static_cast<MayaColorPreferencesTranslator*>(clientData)->syncPreferences();
}

void MayaColorPreferencesTranslator::onIdle(void* clientData)
{
    auto* translator = static_cast<MayaColorPreferencesTranslator*>(clientData);
    if (!translator->syncPreferences()) {
        PXR_NAMESPACE_USING_DIRECTIVE;
        TF_WARN("mayaHydra was not able to track Maya color preferences; fallback colors will be used.");
    }
    // Regardless of whether syncPreferences succeeded or not, remove the callback.
    // It should succeed on the first try; if it did not, we have a bigger problem
    // going on, and we will fall back on default colors anyways. Running the
    // callback continuously could be expensive.
    if (translator->_idleCallbackId != 0) {
        MMessage::removeCallback(translator->_idleCallbackId);
        translator->_idleCallbackId = 0;
    }
}

bool MayaColorPreferencesTranslator::syncPreferences()
{
    // Here is where we specify which colors get translated to the Flow Viewport.
    // trackRGBAColor will map a color name to a Flow Viewport token (and vice-versa).
    // trackIndexedColor will map a color name + table name to a Flow Viewport token (and
    // vice-versa).
    const bool leadReady
        = trackRGBAColor(kLeadColorName, PXR_NS::FvpColorPreferencesTokens->wireframeSelection);
    const bool polymeshActiveReady = trackRGBAColor(
        kPolymeshActiveColorName, PXR_NS::FvpColorPreferencesTokens->wireframeSelectionSecondary);
    const bool polymeshDormantReady = trackRGBAColor(
        kPolymeshDormantColorName, PXR_NS::FvpColorPreferencesTokens->polymeshDormant);
    const bool vertexReady = trackIndexedColor(
        kPolyVertexColorName,
        kActiveColorTableName,
        PXR_NS::FvpColorPreferencesTokens->vertexSelection);
    const bool edgeReady = trackIndexedColor(
        kPolyEdgeColorName,
        kActiveColorTableName,
        PXR_NS::FvpColorPreferencesTokens->edgeSelection);
    const bool faceReady = trackIndexedColor(
        kPolyFaceColorName,
        kActiveColorTableName,
        PXR_NS::FvpColorPreferencesTokens->faceSelection);
    return leadReady && polymeshActiveReady && polymeshDormantReady && vertexReady && edgeReady
        && faceReady;
}

bool MayaColorPreferencesTranslator::getColor(
    const PXR_NS::TfToken& preference,
    PXR_NS::GfVec4f&       outColor) const
{
    auto rgbaColorMapping = _rgbaColorsCache.find(preference);
    if (rgbaColorMapping != _rgbaColorsCache.end()) {
        outColor = rgbaColorMapping->second.color;
        return true;
    }

    auto indexedColorMapping = _indexedColorsCache.find(preference);
    if (indexedColorMapping != _indexedColorsCache.end()) {
        outColor = indexedColorMapping->second.color;
        return true;
    }

    return false;
}

} // namespace MAYAHYDRA_NS_DEF
