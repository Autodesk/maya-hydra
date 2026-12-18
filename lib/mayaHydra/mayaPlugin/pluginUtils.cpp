//
// Copyright 2019 Luma Pictures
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

// GLEW must be included early (for core USD < 21.02), but we need pxr.h first
// so that PXR_VERSION has the correct value.
// We also disable clang-format for this block, since otherwise v10.0.0 fails
// to recognize that "utils.h" is the related header.
// clang-format off
#include <pxr/pxr.h>
// clang-format on

#include "pluginUtils.h"

#include "pluginDebugCodes.h"
#include "renderGlobals.h"
#include "tokens.h"

#include <mayaHydraLib/tokens.h>

#include <pxr/base/arch/library.h>
#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/type.h>
#include <pxr/imaging/glf/contextCaps.h>
#include <pxr/imaging/hgi/capabilities.h>
#include <pxr/imaging/hgi/hgi.h>
#include <pxr/imaging/hgi/tokens.h>
#if HD_API_VERSION >= 98 // PXR_VERSION > 2605
#include <pxr/imaging/hd/rendererCreateArgsSchema.h>
#endif
#include <pxr/imaging/hd/renderCapabilitiesSchema.h>
#include <pxr/imaging/hd/renderDelegate.h>
#include <pxr/imaging/hd/rendererPlugin.h>
#include <pxr/imaging/hd/rendererPluginRegistry.h>
#if HD_API_VERSION >= 101
#include <pxr/imaging/hd/sceneIndexCreateArgsSchema.h>
#elif HD_API_VERSION >= 90
#include <pxr/imaging/hd/sceneIndexInputArgsSchema.h>
#endif
#include <pxr/usdImaging/usdImagingGL/engine.h>

#include <maya/MGlobal.h>
#include <filesystem>
#include <unordered_map>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

    // Declared as a char array (not const char*) so its length is a
    // compile-time constant via sizeof(), removing the need for std::strlen()
    // and avoiding any risk of an over-read on a non-\0-terminated buffer
    // (CWE-126 / CCPP-STRG-30).
    constexpr char TECHNOLOGY_PREVIEW_PREFIX[] = "(Technology Preview) ";
    constexpr std::size_t TECHNOLOGY_PREVIEW_PREFIX_LEN
        = sizeof(TECHNOLOGY_PREVIEW_PREFIX) - 1; // -1 to drop the trailing '\0'
    constexpr auto CMD_RENDER_SUFFIX   = "CmdRender";
    constexpr auto BATCH_RENDER_SUFFIX = "BatchRender";
    constexpr auto RENDER_SUFFIX       = "Render";
    constexpr auto OPTIONS_SUFFIX      = "BatchRenderOptionsString";

    std::filesystem::path _mayaHydraPluginLocation;

// MayaHydra's defaults for render settings that differ from the render delegate's own.
// Keyed by render setting id; applied to every renderer that declares the setting.
const std::unordered_map<TfToken, VtValue, TfToken::HashFunctor>& _RenderSettingDefaultOverrides()
{
    static const std::unordered_map<TfToken, VtValue, TfToken::HashFunctor> overrides = {
        { TfToken("hdFlash:showSkyBackground"), VtValue(true) },
        { TfToken("hdFlash:useAreaLightGuides"), VtValue(false) },
        { TfToken("hdFlash:useAsyncTextureLoading"), VtValue(false) },
    };
    return overrides;
}

bool _SupportsMotionBlur(const HdRendererPlugin& plugin, const HdRenderDelegate* delegate)
{
    const auto isTrue = [](const HdBoolDataSourceHandle& ds) {
        return ds && ds->GetTypedValue(0.0f);
    };
    // USD 26.08 renamed GetSceneIndexInputArgs to GetSceneIndexCreateArgs/HdSceneIndexCreateArgsSchema.
#if HD_API_VERSION >= 101
    if (isTrue(HdSceneIndexCreateArgsSchema(plugin.GetSceneIndexCreateArgs())
                   .GetMotionBlurSupport())) {
        return true;
    }
#elif HD_API_VERSION >= 90
    if (isTrue(HdSceneIndexInputArgsSchema(plugin.GetSceneIndexInputArgs())
                   .GetMotionBlurSupport())) {
        return true;
    }
#endif
    return delegate && isTrue(HdRenderCapabilitiesSchema(delegate->GetCapabilities()).GetMotionBlur());
}

// Calls one of the availability queries Flash's stages plugin exports (see its dlssRuntime.cpp).
// The plugin only declares HdFlDlssVulkanCreationHook when Flash is built with DLSS, and NGX only
// binds to a device while it is alive, so call this while the probe device exists.
bool _QueryFlashDlss(const char* symbol)
{
    const TfType hookType = TfType::FindByName("HdFlDlssVulkanCreationHook");
    if (hookType.IsUnknown()) {
        return false;
    }
    const PlugPluginPtr plugin = PlugRegistry::GetInstance().GetPluginForType(hookType);
    if (!plugin || !plugin->IsLoaded()) {
        return false;
    }
    void* library = ArchLibraryOpen(plugin->GetPath(), ARCH_LIBRARY_NOW);
    if (!library) {
        return false;
    }
    using QueryFn = int (*)();
    const auto query = reinterpret_cast<QueryFn>(ArchLibraryGetSymbolAddress(library, symbol));
    const bool available = query && query() != 0;
    ArchLibraryClose(library);
    return available;
}

// What Flash can do on this machine, for the settings that depend on its device.
struct _FlashDeviceCaps
{
    // Highest HdFlLightingTier.
    int  maxLightingTier = 2; // Soft shadows
    bool dlss = false;
    bool dlssRayReconstruction = false;
};

// Flash only knows these once it has a device, so this creates the device the viewport would
// (see MtohRenderOverride). The lighting tier follows HdFlRenderPipeline::DetectMaxLightingTier:
// the ray-traced tiers need hardware ray tracing, which only the Vulkan and Metal backends of a
// USD with HGI ray tracing report. Flash can still cap lower (no path-trace stage, few OpenGL SSBO
// bindings) and clamps a higher tier itself. DLSS needs a Vulkan device on an NVIDIA GPU, and a
// Flash built with it.
const _FlashDeviceCaps& _DetectFlashDeviceCaps()
{
    static const _FlashDeviceCaps caps = []() {
        _FlashDeviceCaps   result;
        const HgiUniquePtr hgi = Hgi::CreatePlatformDefaultHgi();
        if (hgi && hgi->IsBackendSupported()) {
#if __has_include(<pxr/imaging/hgi/accelerationStructure.h>)
            constexpr int kPathTraced = 6;
            if (hgi->GetAPIName() != HgiTokens->OpenGL
                && hgi->GetCapabilities()->IsSet(HgiDeviceCapabilitiesBitsRayTracing)) {
                result.maxLightingTier = kPathTraced;
            }
#endif
            result.dlss = _QueryFlashDlss("HdFlDlssIsAvailable");
            result.dlssRayReconstruction
                = result.dlss && _QueryFlashDlss("HdFlDlssIsRayReconstructionAvailable");
        }
        TF_DEBUG_MSG(
            MAYAHYDRAPLUGIN_RENDER_SETTINGS_UI,
            "Render settings UI: Flash on %s: lighting tiers up to %d, DLSS %s, DLSS ray "
            "reconstruction %s.\n",
            hgi ? hgi->GetAPIName().GetText() : "no device",
            result.maxLightingTier,
            result.dlss ? "available" : "not available",
            result.dlssRayReconstruction ? "available" : "not available");
        return result;
    }();
    return caps;
}

void _ApplyRenderSettingDefaultOverrides(HdRenderSettingDescriptorList& descriptors)
{
    const auto& overrides = _RenderSettingDefaultOverrides();
    for (auto& desc : descriptors) {
        const auto it = overrides.find(desc.key);
        if (it == overrides.end()) {
            continue;
        }

        // renderGlobals.cpp builds the Maya attribute from the type held by the default
        // value, so an override must have the same type the render delegate declared.
        if (desc.defaultValue.GetType() != it->second.GetType()) {
            TF_WARN(
                "Ignoring default override for render setting '%s': the render delegate "
                "declares type %s, but the override has type %s",
                desc.key.GetText(),
                desc.defaultValue.GetTypeName().c_str(),
                it->second.GetTypeName().c_str());
            continue;
        }

        desc.defaultValue = it->second;
    }
}

std::pair<
    const MayaHydra::MtohRendererDescriptionVector&,
    const MayaHydra::MtohRendererSettings&>
MtohInitializeRenderPlugins()
{
    using Storage = std::
        pair<MayaHydra::MtohRendererDescriptionVector, MayaHydra::MtohRendererSettings>;

    static const Storage ret = []() -> Storage {
        HdRendererPluginRegistry& pluginRegistry = HdRendererPluginRegistry::GetInstance();
        HfPluginDescVector        pluginDescs;
        pluginRegistry.GetPluginDescs(&pluginDescs);

        Storage store;
        store.first.reserve(pluginDescs.size());

        MtohRenderGlobals::OptionsPreamble();

        for (const auto& pluginDesc : pluginDescs) {
            const TfToken     renderer = pluginDesc.id;
            HdRendererPlugin* plugin = pluginRegistry.GetRendererPlugin(renderer);
            if (!plugin) {
                continue;
            }

            // Storm requires GlfContextCaps initialization.
            if (pluginDesc.id == MayaHydraRendererTokens->HdStormRendererPlugin) {
                GlfContextCaps::InitInstance();
            }

#if HD_API_VERSION >= 98 // PXR_VERSION > 2605
            if (!plugin->IsSupported(HdRendererCreateArgsSchema(nullptr))) {
                continue;
            }
#else
            if (!plugin->IsSupported()) {
                continue;
            }
#endif

            // CreateRenderDelegate may fail without GPU context (e.g. Arnold, a
            // dependent USD plugin discovered via MAYA_PXR_PLUGINPATH_NAME). Still
            // register the override; delegate is created at render time. Use empty
            // settings when delegate creation fails.
            HdRenderDelegate* delegate = plugin->CreateRenderDelegate();
            HdRenderSettingDescriptorList rendererSettingDescriptors;
            const bool supportsMotionBlur = _SupportsMotionBlur(*plugin, delegate);
            if (delegate) {
                rendererSettingDescriptors = delegate->GetRenderSettingDescriptors();
                plugin->DeleteRenderDelegate(delegate);
            }
            _ApplyRenderSettingDefaultOverrides(rendererSettingDescriptors);

            auto& settingDescriptors = store.second.emplace(renderer, std::move(rendererSettingDescriptors)).first->second;

            store.first.emplace_back(
                renderer,
                TfToken(TfStringPrintf(
                    "%s%s", MayaHydra::MTOH_RENDER_OVERRIDE_PREFIX, renderer.GetText())),
                TfToken(TfStringPrintf(
                    "%sHydra %s",
                    TECHNOLOGY_PREVIEW_PREFIX,
                    PXR_NS::UsdImagingGLEngine::GetRendererDisplayName(pluginDesc.id).c_str())));
            store.first.back().supportsMotionBlur = supportsMotionBlur;
            MtohRenderGlobals::BuildOptionsMenu(store.first.back(), settingDescriptors);
        }

        // Make sure the static's size doesn't have any extra overhead
        store.first.shrink_to_fit();
        assert(store.first.size() == store.second.size());
        return store;
    }();
    return ret;
}

std::string_view prettyDisplayName(const std::string& srcDisplayName)
{
    auto dn = std::string_view(srcDisplayName);
    // Awkwardly rework what MtohInitializeRenderPlugins() has created.
    // Use the compile-time length of the prefix instead of std::strlen()
    // so we can never over-read past a non-\0-terminated buffer.
    dn.remove_prefix(TECHNOLOGY_PREVIEW_PREFIX_LEN);
    return dn;
}

} // namespace

namespace MAYAHYDRA_NS_DEF {

std::string MtohGetRendererPluginDisplayName(const TfToken& id)
{
    HfPluginDesc pluginDesc;
    if (!TF_VERIFY(HdRendererPluginRegistry::GetInstance().GetPluginDesc(id, &pluginDesc))) {
        return {};
    }

    return pluginDesc.displayName;
}

const MtohRendererDescriptionVector& MtohGetRendererDescriptions()
{
    return MtohInitializeRenderPlugins().first;
}

const MtohRendererSettings& MtohGetRendererSettings()
{
    return MtohInitializeRenderPlugins().second;
}

std::optional<int> MtohGetRenderSettingMaxValue(const TfToken& renderer, const TfToken& key)
{
    static const TfToken kFlashLightingTier("hdFlash:lightingTier");
    // Batch sessions have no settings UI, and may have no context to create a device in. A
    // scene's value must also load unchanged there.
    if (renderer != MayaHydraRendererTokens->HdFlashRendererPlugin || key != kFlashLightingTier
        || MGlobal::mayaState() != MGlobal::kInteractive) {
        return std::nullopt;
    }
    return _DetectFlashDeviceCaps().maxLightingTier;
}

bool MtohIsRenderSettingAvailable(const TfToken& renderer, const TfToken& key)
{
    static const TfToken kFlashDlssMode("hdFlash:dlssMode");
    static const TfToken kFlashDlssRayReconstruction("hdFlash:dlssRayReconstruction");
    // Same as MtohGetRenderSettingMaxValue: no device probe outside interactive sessions.
    if (renderer != MayaHydraRendererTokens->HdFlashRendererPlugin
        || MGlobal::mayaState() != MGlobal::kInteractive) {
        return true;
    }
    if (key == kFlashDlssMode) {
        return _DetectFlashDeviceCaps().dlss;
    }
    if (key == kFlashDlssRayReconstruction) {
        return _DetectFlashDeviceCaps().dlssRayReconstruction;
    }
    return true;
}

void MtohSetMayaHydraPluginLocation(const std::filesystem::path& mayaHydraLocation)
{
    _mayaHydraPluginLocation = mayaHydraLocation;
}

std::filesystem::path MtohGetMayaHydraPluginLocation() 
{ 
    return _mayaHydraPluginLocation;
}

bool registerRenderer(const MtohRendererDescription& desc)
{
    // Renderer registration in Maya is done through the renderer MEL
    // command, with MEL callbacks that implement the various
    // rendering scenarios.  Each Hydra renderer will have its own MEL
    // callbacks, to account for potential differences in the
    // hydraRender MEL command arguments (e.g. Storm requires an
    // OpenGL context).

    // We therefore first call the renderer command with the proper
    // renderer-specific callback names.  We do not add tabs to the
    // render settings UI ("renderer -addGlobalsTab"), nor do we add a
    // Maya renderer settings global node ("renderer
    // -addGlobalsNode"), as these two capabilities are unused by Maya
    // Hydra renderers and will be replaced.

    std::ostringstream cmdStr;
    constexpr auto dq = '"';
    const auto& rn = desc.rendererName;
    cmdStr << "renderer"
           << " -rendererUIName " 
           << dq << prettyDisplayName(desc.displayName.GetString()) << dq
           // Called during command line renders with the Render executable.
           << " -commandRenderProcedure " << rn << CMD_RENDER_SUFFIX
           // Called during batch rendering launched interactively from Maya.
           << " -batchRenderProcedure " << rn << BATCH_RENDER_SUFFIX
           // Called for render current frame launched interactively from Maya.
           << " -renderProcedure " << rn << RENDER_SUFFIX
           // Returns the Hydra-specific command line arguments to the Render
           // executable on batch render from interactive mode.
           << " -batchRenderOptionsStringProcedure " << rn << OPTIONS_SUFFIX
           << " -cancelBatchRenderProcedure batchRender"
           << " -showBatchRenderProcedure " << dq << "batchRender -showImage true" << dq
           << " -renderSequenceProcedure mayaRenderSequence"
           << " -supportColorManagement true"
           // Need these to list Hydra-based renderers.
           << " -capability isHydra -capabilityValue true"
           // To avoid breaking the render settings UI we add the Common tab,
           // even though we don't use it.
           << " -addGlobalsTab Common createMayaSoftwareCommonGlobalsTab updateMayaSoftwareCommonGlobalsTab"
           << " " << desc.rendererName;

    if (MGlobal::executeCommand(cmdStr.str().c_str()) != MS::kSuccess) {
        return false;
    }

    // Next, define the callback procedures themselves.

    //
    // HYDRA-2025: we need a mechanism so that a renderer can describe its
    // requirements to MayaHydra.  Could be a MayaHydra-specific JSON file.
    // Currently hard-code Storm requirement for an OpenGL context.
    //
    const bool needsGpu = (rn.GetString().find("Storm") != std::string::npos);

    std::ostringstream cbStr;
    cbStr << "global proc " << rn << CMD_RENDER_SUFFIX << "(string $option)\n"
          << "{\n" 
          << "hydraRender -renderer " << rn 
          << (needsGpu ? " -gpu 1" : "") << ";\n"
          << "}\n\n"
          << "global proc " << rn << BATCH_RENDER_SUFFIX << "(string $option)\n"
          << "{\n"
          << "hydraRender -renderer " << rn
          << (needsGpu ? " -gpu 1" : "") << ";\n"
          << "}\n\n"
          << "global proc " << rn << RENDER_SUFFIX 
          << "(int $width, int $height, int $doShadows, int $doGlowPass, string $camera, string $option)\n"
          << "{\n"
          // Interactive Maya provides OpenGL context if renderer requires it.
          << "hydraRender -renderer " << rn << ";\n"
          << "}\n\n"
          << "global proc string " << rn << OPTIONS_SUFFIX << "()\n"
          << "{\n"
          << "return " << dq << " -r " << rn << " " << dq << ";\n"
          << "}\n";

    if (MGlobal::executeCommand(cbStr.str().c_str()) != MS::kSuccess) {
        return false;
    }

    return true;
}

} // namespace MAYAHYDRA_NS_DEF
