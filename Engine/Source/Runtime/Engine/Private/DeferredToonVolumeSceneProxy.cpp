#include "DeferredToonVolumeSceneProxy.h"
#include "Components/DeferredToonVolumeComponent.h"
#include "Engine/DeferredToonInputRegistry.h"
#include "Engine/DeferredToonStyleProfile.h"
#include "Curves/CurveFloat.h"
#include "Curves/CurveLinearColor.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h" // [DeferredToon]
#include "Engine/VolumeTexture.h"
#include "TextureResource.h"
#include "SceneInterface.h"
#include "RHICommandList.h"

// [DeferredToon] Copies curves, bounds, transforms, and optional Texture3D resources to the render thread.
FDeferredToonVolumeSceneProxy::FDeferredToonVolumeSceneProxy(const UDeferredToonVolumeComponent* Component)
{
    check(Component);
    DebugPreviewKey = FObjectKey(Component);
    bEnabled = Component->bEnabled;
    EdgeFalloff = Component->EdgeFalloff;
    ShadowColorVolumeWeight = Component->ShadowColorVolumeWeight;
    BlendWeight = Component->BlendWeight;
    // [DeferredToon] Also normalize programmatic assignments that bypass the setter/PostLoad.
    OutputMode = static_cast<uint8>(Component->OutputMode == EDeferredToonVolumeOutputMode::RecomposeDiffuse
        ? EDeferredToonVolumeOutputMode::DirectLightGrade : Component->OutputMode);
    // [DeferredToon] Capture actual endpoints, not the legacy half-texel LUT
    // samples. Changing this mode must not change the legacy curve mapping.
    BaseColorWeight = FMath::Clamp(Component->BaseColorWeight, 0.0f, 1.0f);
    ToonShadowThreshold = FMath::Clamp(Component->ToonShadowThreshold, 0.001f, 1.0f);
    ToonLitColor = Component->LightingColorCurve ? Component->LightingColorCurve->GetLinearColorValue(1.0f) : FLinearColor::White;
    ToonDarkColor = Component->ShadowColorCurve ? Component->ShadowColorCurve->GetLinearColorValue(1.0f) : FLinearColor::Black;
    // [DeferredToon] Snapshot selection and color policy, never retain a UObject on the render thread.
    EffectiveLightThreshold = Component->EffectiveLightThreshold;
    LitColorReplaceWeight = Component->LitColorReplaceWeight;
    ShadowColorReplaceWeight = Component->ShadowColorReplaceWeight;
    OtherLightingWeight = Component->OtherLightingWeight;
    // [DeferredToon] Sanitize numeric limits at the render boundary as well as in UI.
    DirectSpecularStyle = static_cast<uint8>(Component->DirectSpecularStyle); // [DeferredToon]
    DirectSpecularThreshold = FMath::IsFinite(Component->DirectSpecularThreshold) ? FMath::Max(Component->DirectSpecularThreshold, 0.0f) : 0.1f;
    for (auto& Params : SpecularBandParams) { Params = FVector4f(0, 0, 0, 0); }
    TArray<FDeferredToonSpecularBand> Bands;
    for (int32 Index = 0; Index < FMath::Min(Component->DirectSpecularBands.Num(), MaxSpecularBands); ++Index)
    {
        auto Band = Component->DirectSpecularBands[Index];
        if (!FMath::IsFinite(Band.MinHighlight) || !FMath::IsFinite(Band.OutputLevel)) { continue; }
        Band.MinHighlight = FMath::Max(Band.MinHighlight, 0.0f);
        Band.OutputLevel = FMath::Clamp(Band.OutputLevel, 0.0f, 1.0f);
        Bands.Add(Band);
    }
    Bands.StableSort([](const FDeferredToonSpecularBand& A, const FDeferredToonSpecularBand& B) { return A.MinHighlight < B.MinHighlight; });
    SpecularBandCount = Bands.Num();
    for (uint32 Index = 0; Index < SpecularBandCount; ++Index)
    {
        SpecularBandParams[Index] = FVector4f(Bands[Index].MinHighlight, Bands[Index].OutputLevel, 0, 0);
    }
    DirectSpecularColorMode = static_cast<uint8>(Component->DirectSpecularColorMode);
    DirectSpecularColor = Component->DirectSpecularColor;
    DirectSpecularIntensity = FMath::IsFinite(Component->DirectSpecularIntensity) ? FMath::Max(Component->DirectSpecularIntensity, 0.0f) : 1.0f;
    bOverrideEmissive = Component->bOverrideEmissive;
    EmissiveIntensity = FMath::IsFinite(Component->EmissiveIntensity) ? FMath::Max(Component->EmissiveIntensity, 0.0f) : 1.0f;
    bOverrideIndirectSpecular = Component->bOverrideIndirectSpecular;
    bOnlyTaggedReflections = Component->bOnlyTaggedReflections;
    ReflectionStyle = Component->ReflectionStyle == EDeferredToonReflectionStyle::TwoTone ? 2u
        : Component->ReflectionStyle == EDeferredToonReflectionStyle::HardBands ? 1u : 0u;
    bStabilizeReflections = Component->bStabilizeReflections;
    ReflectionDetailRadius = FMath::IsFinite(Component->ReflectionDetailRadius) ? FMath::Clamp(Component->ReflectionDetailRadius, 0.0f, 8.0f) : 2.0f;
    ReflectionBandCount = FMath::Clamp(Component->ReflectionBandCount, 2, 8);
    ReflectionBandRange = FMath::IsFinite(Component->ReflectionBandRange) ? FMath::Clamp(Component->ReflectionBandRange, 0.0001f, 65504.0f) : 1.0f;
    if (ReflectionStyle == 2u)
    {
        // With two square-root bands, the boundary is Range / 4. Output RGB is
        // independent of this virtual range in TwoTone mode.
        ReflectionBandCount = 2;
        ReflectionBandRange = 4.0f * (FMath::IsFinite(Component->ReflectionTwoToneThreshold)
            ? FMath::Clamp(Component->ReflectionTwoToneThreshold, 0.0001f, 16376.0f) : 0.1f);
    }
    ReflectionDarkColor = Component->ReflectionDarkColor;
    ReflectionDarkColor.R = FMath::IsFinite(ReflectionDarkColor.R) ? FMath::Clamp(ReflectionDarkColor.R, 0.0f, 65504.0f) : 0.0f;
    ReflectionDarkColor.G = FMath::IsFinite(ReflectionDarkColor.G) ? FMath::Clamp(ReflectionDarkColor.G, 0.0f, 65504.0f) : 0.0f;
    ReflectionDarkColor.B = FMath::IsFinite(ReflectionDarkColor.B) ? FMath::Clamp(ReflectionDarkColor.B, 0.0f, 65504.0f) : 0.0f;
    IndirectSpecularIntensity = FMath::IsFinite(Component->IndirectSpecularIntensity) ? FMath::Max(Component->IndirectSpecularIntensity, 0.0f) : 1.0f;
    bOverrideIndirectDiffuse = Component->bOverrideIndirectDiffuse;
    IndirectDiffuseStyle = static_cast<uint8>(Component->IndirectDiffuseStyle);
    IndirectDiffuseThreshold = FMath::Max(Component->IndirectDiffuseThreshold, 0.0f);
    IndirectDiffuseDarkColor = Component->IndirectDiffuseDarkColor;
    IndirectDiffuseIntensity = FMath::Max(Component->IndirectDiffuseIntensity, 0.0f);
    IndirectDiffuseColor = Component->IndirectDiffuseColor;
    IndirectDiffuseColorReplaceWeight = FMath::Clamp(Component->IndirectDiffuseColorReplaceWeight, 0.0f, 1.0f);
    // [DeferredToon] Bound runtime values before passing them to the shader.
    bOverrideSkyOcclusion = Component->bOverrideSkyOcclusion;
    SkyOcclusionStrength = FMath::Clamp(Component->SkyOcclusionStrength, 0.0f, 1.0f);
    SkyOcclusionColor = Component->SkyOcclusionColor;
    SkyOcclusionColorReplaceWeight = FMath::Clamp(Component->SkyOcclusionColorReplaceWeight, 0.0f, 1.0f);
    bOverrideLumenShortRangeAO = Component->bOverrideLumenShortRangeAO; // [DeferredToon]
    LumenShortRangeAOStrength = FMath::Clamp(Component->LumenShortRangeAOStrength, 0.0f, 1.0f);
    // [DeferredToon] Resolve the single control into provider settings, once per proxy update.
    bHardIndirectOcclusion = Component->IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::HardTwoTone;
    MaterialOcclusionMode = Component->MaterialOcclusionMode == EDeferredToonMaterialOcclusionMode::Grayscale ? 1
        : Component->MaterialOcclusionMode == EDeferredToonMaterialOcclusionMode::HardTwoTone ? 2 : 0;
    MaterialOcclusionStrength = FMath::IsFinite(Component->MaterialOcclusionStrength) ? FMath::Clamp(Component->MaterialOcclusionStrength, 0.0f, 1.0f) : 1.0f;
    MaterialOcclusionThreshold = FMath::IsFinite(Component->MaterialOcclusionThreshold) ? FMath::Clamp(Component->MaterialOcclusionThreshold, 0.0f, 1.0f) : 0.5f;
    IndirectOcclusionThreshold = FMath::Clamp(Component->IndirectOcclusionThreshold, 0.0f, 1.0f);
    bUnifiedIndirectOcclusion = bHardIndirectOcclusion || Component->IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::Unified;
    if (bUnifiedIndirectOcclusion)
    {
        bOverrideSkyOcclusion = bOverrideLumenShortRangeAO = true;
        SkyOcclusionStrength = LumenShortRangeAOStrength = FMath::Clamp(Component->IndirectOcclusionStrength, 0.0f, 1.0f);
        SkyOcclusionColorReplaceWeight = 0.0f; // No legacy tint leakage into unified mode.
    }
    else if (Component->IndirectOcclusionMode != EDeferredToonIndirectOcclusionMode::Legacy)
    {
        bOverrideSkyOcclusion = bOverrideLumenShortRangeAO = false;
    }
    // [DeferredToon] Resolve authored bands once per proxy update, not per pixel.
    static_assert(MaxLightBands == UDeferredToonVolumeComponent::MaxLightBands);
    for (int32 Index = 0; Index < MaxLightBands; ++Index)
    {
        LightBandParams[Index] = FVector4f(0, 0, 0, 0);
        LightBandColors[Index] = FVector4f(0, 0, 0, 1);
    }
    if (Component->bUseLightBands && Component->LightBands.Num() >= 2)
    {
        TArray<FDeferredToonLightBand> SortedBands;
        SortedBands.Append(Component->LightBands.GetData(), FMath::Min(Component->LightBands.Num(), MaxLightBands));
        for (FDeferredToonLightBand& Band : SortedBands)
        {
            Band.MinResponse = FMath::IsFinite(Band.MinResponse) ? FMath::Max(Band.MinResponse, 0.0f) : 0.0f;
            Band.Value = FMath::IsFinite(Band.Value) ? FMath::Clamp(Band.Value, 0.0f, 1.0f) : 0.0f;
            Band.ShadowMappingWeight = FMath::IsFinite(Band.ShadowMappingWeight) ? FMath::Clamp(Band.ShadowMappingWeight, 0.0f, 1.0f) : 0.0f;
        }
        SortedBands.StableSort([](const FDeferredToonLightBand& A, const FDeferredToonLightBand& B) { return A.MinResponse < B.MinResponse; });
        SortedBands[0].MinResponse = 0.0f;
        LightBandCount = SortedBands.Num();
        for (uint32 Index = 0; Index < LightBandCount; ++Index)
        {
            const FDeferredToonLightBand& Band = SortedBands[Index];
            const FLinearColor Color = Band.bOverrideColor ? Band.Color
                : Component->LightBandColorCurve ? Component->LightBandColorCurve->GetLinearColorValue(Band.Value)
                : FMath::Lerp(ToonDarkColor, ToonLitColor, Band.Value);
            LightBandParams[Index] = FVector4f(Band.MinResponse, Band.Value, Band.ShadowMappingWeight,
                FMath::Lerp(FMath::Clamp(ShadowColorReplaceWeight, 0.0f, 1.0f), FMath::Clamp(LitColorReplaceWeight, 0.0f, 1.0f), Band.Value));
            LightBandColors[Index] = FVector4f(Color.R, Color.G, Color.B, 1.0f);
        }
    }
    ShadowTextureWeight = Component->ShadowTextureWeight;
    ShadowTextureTiling = Component->ShadowTextureTiling;
    ShadowTextureOffset = Component->ShadowTextureOffset;
    const float Variation = FMath::IsFinite(Component->ShadowTextureVariation)
        ? FMath::Clamp(Component->ShadowTextureVariation, 0.0f, 1.0f) : 0.0f;
    const float SecondaryScale = FMath::IsFinite(Component->ShadowTextureSecondaryScale)
        ? FMath::Clamp(Component->ShadowTextureSecondaryScale, 0.1f, 8.0f) : 1.37f;
    const float SecondaryRotation = FMath::IsFinite(Component->ShadowTextureSecondaryRotation)
        ? FMath::UnwindDegrees(FMath::Fmod(Component->ShadowTextureSecondaryRotation, 360.0f)) : 37.0f;
    float SecondarySin, SecondaryCos;
    FMath::SinCos(&SecondarySin, &SecondaryCos, FMath::DegreesToRadians(SecondaryRotation));
    ShadowTextureVariationParams = FVector4f(SecondaryCos * SecondaryScale, SecondarySin * SecondaryScale, Variation, 0.0f);
    if (UTexture2D* Texture = Component->ShadowTexture)
    {
        if (FTextureResource* Resource = Texture->GetResource())
        {
            ShadowTextureResource = Resource->TextureRHI;
            bShadowTextureValid = ShadowTextureResource.IsValid();
        }
    }
    bEnableOutline = Component->bEnableOutline && (OutputMode == 3u || OutputMode == 4u);
    bOutlineSilhouette = Component->bOutlineSilhouette;
    bOutlineDiffuseBands = Component->bOutlineDiffuseBands;
    AdditionalOutlineSources = uint32(Component->AdditionalOutlineSources) & 63u;
    bStabilizeOutlines = Component->bStabilizeOutlines;
    OutlineTextureContrast = FMath::IsFinite(Component->OutlineTextureContrast) ? FMath::Clamp(Component->OutlineTextureContrast, 0.01f, 1.0f) : 0.15f;
    OutlineWidth = FMath::IsFinite(Component->OutlineWidth) ? FMath::Clamp(Component->OutlineWidth, 1.0f, 3.0f) : 2.0f;
    OutlineOpacity = FMath::IsFinite(Component->OutlineOpacity) ? FMath::Clamp(Component->OutlineOpacity, 0.0f, 1.0f) : 1.0f;
    OutlineDepthThreshold = FMath::IsFinite(Component->OutlineDepthThreshold) ? FMath::Clamp(Component->OutlineDepthThreshold, 0.001f, 0.2f) : 0.02f;
    OutlineColor = Component->OutlineColor;
    for (int32 Channel = 0; Channel < 3; ++Channel)
    {
        OutlineColor.Component(Channel) = FMath::IsFinite(OutlineColor.Component(Channel))
            ? FMath::Clamp(OutlineColor.Component(Channel), 0.0f, 65504.0f) : 0.0f;
    }
    // Region equivalence depends on authored mapping, never on scene luminance.
    for (int32 Index = 0; Index < MaxLightBands; ++Index) { OutlineRegionLabels[Index] = Index + 1; }
    if (LightBandCount > 0)
    {
        for (uint32 Index = 1; Index < LightBandCount; ++Index)
        {
            for (uint32 Other = 0; Other < Index; ++Other)
            {
                if (LightBandColors[Index] == LightBandColors[Other]
                    && LightBandParams[Index].Z == LightBandParams[Other].Z
                    && LightBandParams[Index].W == LightBandParams[Other].W)
                { OutlineRegionLabels[Index] = OutlineRegionLabels[Other]; break; }
            }
        }
    }
    else if (ToonLitColor == ToonDarkColor && LitColorReplaceWeight == ShadowColorReplaceWeight
        && ShadowTextureWeight <= 0.0f && ShadowColorVolumeWeight <= 0.0f)
    { OutlineRegionLabels[1] = OutlineRegionLabels[0]; }
    DebugView = static_cast<uint8>(Component->DebugView);
    bUseStyleProfile = Component->StyleSource == EDeferredToonStyleSource::StyleProfile &&
        Component->StyleProfile != nullptr && Component->StyleProfile->Layers.Num() > 0;
    bUseInlineStyleLayers = Component->StyleSource == EDeferredToonStyleSource::InlineLayers &&
        Component->StyleLayers.Num() > 0;
    const TArray<FDeferredToonStyleInputLayer>* AuthoredLayers = nullptr;
    if (bUseStyleProfile)
    {
        AuthoredLayers = &Component->StyleProfile->Layers;
    }
    else if (bUseInlineStyleLayers)
    {
        AuthoredLayers = &Component->StyleLayers;
    }
    if (AuthoredLayers)
    {
        const int32 LayerCount = FMath::Min(AuthoredLayers->Num(), FDeferredToonInputStack::MaxInputLayers);
        InputStack.NumLayers = static_cast<uint32>(LayerCount);
        for (int32 Index = 0; Index < LayerCount; ++Index)
        {
            const FDeferredToonStyleInputLayer& AuthoredLayer = (*AuthoredLayers)[Index];
            FDeferredToonInputLayer& RuntimeLayer = InputStack.Layers[Index];
            RuntimeLayer = FDeferredToonInputRegistry::MakeFallbackLayer(
                static_cast<EDeferredToonInputId>(static_cast<uint16>(AuthoredLayer.InputId)));
            RuntimeLayer.Channel = static_cast<EDeferredToonInputChannel>(static_cast<uint8>(AuthoredLayer.Channel));
            RuntimeLayer.Operation = static_cast<EDeferredToonLayerOperation>(static_cast<uint8>(AuthoredLayer.Operation));
            RuntimeLayer.bInvert = AuthoredLayer.bInvert ? 1u : 0u;
            RuntimeLayer.Weight = FMath::Clamp(AuthoredLayer.Weight, 0.0f, 1.0f);
        }
    }
    Priority = Component->Priority;
    ObjectID = Component->ObjectID;
    StableSortPath = Component->GetPathName();
    StableSortKey = GetTypeHash(StableSortPath);
    if (StableSortKey == 0) StableSortKey = 1;
    LocalBoxExtent = Component->BoxExtent.ComponentMax(FVector(1.0f));
    UpdateComponentTransform(Component->GetComponentTransform());

    for (int32 Index = 0; Index < CurveSampleCount; ++Index)
    {
        const float SampleTime = (float(Index) + 0.5f) / float(CurveSampleCount);
        FalloffSamples[Index] = Component->FalloffCurve ? Component->FalloffCurve->GetFloatValue(SampleTime) : 1.0f;
        LightingColorSamples[Index] = Component->LightingColorCurve ? Component->LightingColorCurve->GetLinearColorValue(SampleTime) : FLinearColor::White;
    }
    if (UVolumeTexture* Volume = Component->ShadowColorVolume)
    {
        if (FTextureResource* Resource = Volume->GetResource())
        {
            ShadowColorVolumeResource = Resource->TextureRHI;
            bShadowColorVolumeValid = ShadowColorVolumeResource.IsValid();
        }
    }
}

FDeferredToonVolumeSceneProxy::~FDeferredToonVolumeSceneProxy() = default;

void FDeferredToonVolumeSceneProxy::UpdateComponentTransform(const FTransform& Transform)
{
    WorldTransform = Transform;
    InverseTransform = Transform.Inverse();
    WorldBounds = FBox(-LocalBoxExtent, LocalBoxExtent).TransformBy(WorldTransform);
}

FDeferredToonVolumeSceneProxy* CreateDeferredToonVolumeSceneProxy(const UDeferredToonVolumeComponent* Component)
{
    return Component ? new FDeferredToonVolumeSceneProxy(Component) : nullptr;
}

void AddDeferredToonVolumeProxy(FSceneInterface* Scene, FDeferredToonVolumeSceneProxy* Proxy)
{
    if (Scene && Proxy) Scene->AddDeferredToonVolume(Proxy);
}

void RemoveDeferredToonVolumeProxy(FSceneInterface* Scene, FDeferredToonVolumeSceneProxy* Proxy)
{
    if (Scene && Proxy) Scene->RemoveDeferredToonVolume(Proxy);
}

void UpdateDeferredToonVolumeProxyTransform(FDeferredToonVolumeSceneProxy* Proxy, const FTransform& Transform)
{
    if (Proxy) Proxy->UpdateComponentTransform(Transform);
}

void DestroyDeferredToonVolumeSceneProxy(FDeferredToonVolumeSceneProxy* Proxy)
{
    delete Proxy;
}
