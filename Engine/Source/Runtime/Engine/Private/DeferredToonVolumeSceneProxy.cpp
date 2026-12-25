#include "DeferredToonVolumeSceneProxy.h"
#include "Engine/DeferredToonShadingProfile.h"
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
    const auto* Shared = Component->SharedShadingProfile.Get();
#define TOON_SHARED_FIELD(Name) const auto& Style_##Name = Shared ? Shared->Name : Component->Name;
#include "DeferredToonSharedStyleFields.inl"
#undef TOON_SHARED_FIELD
    DebugPreviewKey = FObjectKey(Component);
    bRegionComposition = Component->Composition == EDeferredToonVolumeComposition::Region;
    const auto ResolveDistance = [](const auto& Source)
    {
        FVector4f Settings(0.f, 0.f, 0.f, InheritDistanceTier);
        switch (Source.DistanceTierMode)
        {
        case EDeferredToonDistanceMode::Disabled:
            Settings.W = 0.f;
            break;
        case EDeferredToonDistanceMode::Fixed:
            Settings.W = float(Source.FixedDistanceTier);
            break;
        case EDeferredToonDistanceMode::Automatic:
        {
            const auto Centimeters = [](float Meters, float Minimum)
            {
                const float Cm = Meters * 100.f;
                return FMath::IsFinite(Cm) ? FMath::Max(Cm, Minimum) : Minimum;
            };
            const float Middle = Centimeters(Source.MiddleStartMeters, 0.f);
            const float Far = Centimeters(Source.FarStartMeters, Middle);
            Settings = FVector4f(Middle, Far, Centimeters(Source.SilhouetteStartMeters, Far), AutomaticDistanceTier);
            break;
        }
        default:
            break;
        }
        return Settings;
    };
    RegionDistanceSettings = Shared && Shared->bOverrideDistanceTiers ? ResolveDistance(*Shared) : ResolveDistance(*Component);
    ShadingGroupKey = Shared ? FObjectKey(Shared) : DebugPreviewKey;
    const FVector TextureOrigin = Style_RegionTextureOrigin.ContainsNaN() ? FVector::ZeroVector : Style_RegionTextureOrigin;
    const FRotator TextureRotation = Style_RegionTextureRotation.ContainsNaN() ? FRotator::ZeroRotator : Style_RegionTextureRotation;
    const FVector TextureSize = Style_RegionTextureSize.ContainsNaN() ? FVector(1000.0) : Style_RegionTextureSize.ComponentMax(FVector(1.0));
    WorldToRegionTexture = FMatrix44f(FTransform(TextureRotation, TextureOrigin, TextureSize).ToInverseMatrixWithScale());
    bEnabled = Component->bEnabled;
    EdgeFalloff = Component->EdgeFalloff;
    ShadowColorVolumeWeight = Style_ShadowColorVolumeWeight;
    BlendWeight = Component->BlendWeight;
    // [DeferredToon] Also normalize programmatic assignments that bypass the setter/PostLoad.
    OutputMode = static_cast<uint8>(Style_OutputMode == EDeferredToonVolumeOutputMode::RecomposeDiffuse
        ? EDeferredToonVolumeOutputMode::DirectLightGrade : Style_OutputMode);
    // [DeferredToon] Capture actual endpoints, not the legacy half-texel LUT
    // samples. Changing this mode must not change the legacy curve mapping.
    BaseColorWeight = FMath::Clamp(Style_BaseColorWeight, 0.0f, 1.0f);
    static_assert(MaterialClassCount == int32(EDeferredToonMaterialClass::Custom) + 1);
    const auto Unit = [](float V) { return FMath::IsFinite(V) ? FMath::Clamp(V, 0.f, 1.f) : 0.f; };
    const auto ChannelValue = [](float V) { return FMath::IsFinite(V) ? FMath::Clamp(V, 0.f, 65504.f) : 0.f; };
    const float Lit = Style_bSeparateBaseColorWeights ? Unit(Style_LitBaseColorWeight) : BaseColorWeight;
    const float Dark = Style_bSeparateBaseColorWeights ? Unit(Style_ShadowBaseColorWeight) : BaseColorWeight;
    for (auto& Row : MaterialWeights) { Row = FVector4f(Lit, Dark, 0.f, 0.f); }
    for (auto& Row : MaterialTints) { Row = FVector4f(0.f, 0.f, 0.f, 0.f); }
    MaterialWeights[0].Z = Style_bSeparateBaseColorWeights ? 1.f : 0.f;
    MaterialWeights[0].W = Style_bInferMaterialClasses ? 1.f : 0.f;
    const FDeferredToonClassPalette* ClassPalettes[MaterialClassCount] = {};
    for (const FDeferredToonMaterialResponse& Response : Style_MaterialResponses)
    {
        const int32 Id = int32(Response.MaterialClass);
        if (Id <= 0 || Id >= MaterialClassCount) { continue; }
        MaterialWeights[0].Z = 1.f;
        MaterialWeights[Id] = FVector4f(Unit(Response.LitBaseColorWeight), Unit(Response.ShadowBaseColorWeight), 0.f, 0.f);
        ClassPalettes[Id] = &Response.BandPalette;
        const FLinearColor& Tint = Response.ShadowTint;
        MaterialTints[Id] = FVector4f(ChannelValue(Tint.R), ChannelValue(Tint.G), ChannelValue(Tint.B), Unit(Response.ShadowTintWeight));
    }
    ToonShadowThreshold = FMath::Clamp(Style_ToonShadowThreshold, 0.001f, 1.0f);
    const bool bLightDriven = OutputMode == static_cast<uint8>(EDeferredToonVolumeOutputMode::DirectLightGrade);
    ToonLitColor = !bLightDriven && Style_LightingColorCurve ? Style_LightingColorCurve->GetLinearColorValue(1.0f) : FLinearColor::White;
    ToonDarkColor = Style_ShadowColorCurve ? Style_ShadowColorCurve->GetLinearColorValue(1.0f) : FLinearColor::Black;
    // [DeferredToon] Snapshot selection and color policy, never retain a UObject on the render thread.
    EffectiveLightThreshold = Style_EffectiveLightThreshold;
    LitColorReplaceWeight = bLightDriven ? 1.0f : Style_LitColorReplaceWeight;
    ShadowColorReplaceWeight = Style_ShadowColorReplaceWeight;
    OtherLightingWeight = Style_OtherLightingWeight;
    // [DeferredToon] Sanitize numeric limits at the render boundary as well as in UI.
    DirectSpecularStyle = static_cast<uint8>(Style_DirectSpecularStyle); // [DeferredToon]
    DirectSpecularThreshold = FMath::IsFinite(Style_DirectSpecularThreshold) ? FMath::Max(Style_DirectSpecularThreshold, 0.0f) : 0.1f;
    for (auto& Params : SpecularBandParams) { Params = FVector4f(0, 0, 0, 0); }
    TArray<FDeferredToonSpecularBand> Bands;
    for (int32 Index = 0; Index < FMath::Min(Style_DirectSpecularBands.Num(), MaxSpecularBands); ++Index)
    {
        auto Band = Style_DirectSpecularBands[Index];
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
    DirectSpecularColorMode = static_cast<uint8>(Style_DirectSpecularColorMode);
    DirectSpecularColor = Style_DirectSpecularColor;
    DirectSpecularIntensity = FMath::IsFinite(Style_DirectSpecularIntensity) ? FMath::Max(Style_DirectSpecularIntensity, 0.0f) : 1.0f;
    bOverrideEmissive = Style_bOverrideEmissive;
    EmissiveIntensity = FMath::IsFinite(Style_EmissiveIntensity) ? FMath::Max(Style_EmissiveIntensity, 0.0f) : 1.0f;
    bOverrideIndirectSpecular = Style_bOverrideIndirectSpecular;
    bOnlyTaggedReflections = Style_bOnlyTaggedReflections;
    ReflectionStyle = Style_ReflectionStyle == EDeferredToonReflectionStyle::TwoTone ? 2u
        : Style_ReflectionStyle == EDeferredToonReflectionStyle::HardBands ? 1u : 0u;
    bStabilizeReflections = Style_bStabilizeReflections;
    ReflectionDetailRadius = FMath::IsFinite(Style_ReflectionDetailRadius) ? FMath::Clamp(Style_ReflectionDetailRadius, 0.0f, 8.0f) : 2.0f;
    ReflectionBandCount = FMath::Clamp(Style_ReflectionBandCount, 2, 8);
    ReflectionBandRange = FMath::IsFinite(Style_ReflectionBandRange) ? FMath::Clamp(Style_ReflectionBandRange, 0.0001f, 65504.0f) : 1.0f;
    if (ReflectionStyle == 2u)
    {
        // With two square-root bands, the boundary is Range / 4. Output RGB is
        // independent of this virtual range in TwoTone mode.
        ReflectionBandCount = 2;
        ReflectionBandRange = 4.0f * (FMath::IsFinite(Style_ReflectionTwoToneThreshold)
            ? FMath::Clamp(Style_ReflectionTwoToneThreshold, 0.0001f, 16376.0f) : 0.1f);
    }
    ReflectionDarkColor = Style_ReflectionDarkColor;
    ReflectionDarkColor.R = FMath::IsFinite(ReflectionDarkColor.R) ? FMath::Clamp(ReflectionDarkColor.R, 0.0f, 65504.0f) : 0.0f;
    ReflectionDarkColor.G = FMath::IsFinite(ReflectionDarkColor.G) ? FMath::Clamp(ReflectionDarkColor.G, 0.0f, 65504.0f) : 0.0f;
    ReflectionDarkColor.B = FMath::IsFinite(ReflectionDarkColor.B) ? FMath::Clamp(ReflectionDarkColor.B, 0.0f, 65504.0f) : 0.0f;
    IndirectSpecularIntensity = FMath::IsFinite(Style_IndirectSpecularIntensity) ? FMath::Max(Style_IndirectSpecularIntensity, 0.0f) : 1.0f;
    bOverrideIndirectDiffuse = Style_bOverrideIndirectDiffuse;
    IndirectDiffuseStyle = static_cast<uint8>(Style_IndirectDiffuseStyle);
    IndirectDiffuseThreshold = FMath::Max(Style_IndirectDiffuseThreshold, 0.0f);
    IndirectDiffuseDarkColor = Style_IndirectDiffuseDarkColor;
    IndirectDiffuseIntensity = FMath::Max(Style_IndirectDiffuseIntensity, 0.0f);
    IndirectDiffuseColor = Style_IndirectDiffuseColor;
    IndirectDiffuseColorReplaceWeight = FMath::Clamp(Style_IndirectDiffuseColorReplaceWeight, 0.0f, 1.0f);
    // [DeferredToon] Bound runtime values before passing them to the shader.
    ScreenSpaceAO = FVector3f(
        Style_ScreenSpaceAOMode <= EDeferredToonScreenSpaceAOMode::StableBinary ? float(Style_ScreenSpaceAOMode) : 0.f,
        FMath::IsFinite(Style_ScreenSpaceAOThreshold) ? FMath::Clamp(Style_ScreenSpaceAOThreshold, 0.f, 1.f) : 0.62f,
        FMath::IsFinite(Style_ScreenSpaceAOStrength) ? FMath::Clamp(Style_ScreenSpaceAOStrength, 0.f, 1.f) : 0.35f);
    const FLinearColor& Deep = Style_ScreenSpaceAODeepColor;
    ScreenSpaceAOPalette = FVector4f(ChannelValue(Deep.R), ChannelValue(Deep.G), ChannelValue(Deep.B), Unit(Style_ScreenSpaceAOColorWeight));
    bOverrideSkyOcclusion = Style_bOverrideSkyOcclusion;
    SkyOcclusionStrength = FMath::Clamp(Style_SkyOcclusionStrength, 0.0f, 1.0f);
    SkyOcclusionColor = Style_SkyOcclusionColor;
    SkyOcclusionColorReplaceWeight = FMath::Clamp(Style_SkyOcclusionColorReplaceWeight, 0.0f, 1.0f);
    // [DeferredToon] Resolve the single control into provider settings, once per proxy update.
    bHardIndirectOcclusion = Style_IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::HardTwoTone;
    MaterialOcclusionMode = Style_MaterialOcclusionMode == EDeferredToonMaterialOcclusionMode::Grayscale ? 1
        : Style_MaterialOcclusionMode == EDeferredToonMaterialOcclusionMode::HardTwoTone ? 2 : 0;
    MaterialOcclusionStrength = FMath::IsFinite(Style_MaterialOcclusionStrength) ? FMath::Clamp(Style_MaterialOcclusionStrength, 0.0f, 1.0f) : 1.0f;
    MaterialOcclusionThreshold = FMath::IsFinite(Style_MaterialOcclusionThreshold) ? FMath::Clamp(Style_MaterialOcclusionThreshold, 0.0f, 1.0f) : 0.5f;
    IndirectOcclusionThreshold = FMath::Clamp(Style_IndirectOcclusionThreshold, 0.0f, 1.0f);
    bUnifiedIndirectOcclusion = bHardIndirectOcclusion || Style_IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::Unified;
    if (bUnifiedIndirectOcclusion)
    {
        bOverrideSkyOcclusion = true;
        SkyOcclusionStrength = FMath::Clamp(Style_IndirectOcclusionStrength, 0.0f, 1.0f);
        SkyOcclusionColorReplaceWeight = 0.0f; // No legacy tint leakage into unified mode.
    }
    else if (Style_IndirectOcclusionMode != EDeferredToonIndirectOcclusionMode::Legacy)
    {
        bOverrideSkyOcclusion = false;
    }
    // [DeferredToon] Resolve authored bands once per proxy update, not per pixel.
    static_assert(MaxLightBands == UDeferredToonVolumeComponent::MaxLightBands);
    for (int32 Index = 0; Index < MaxLightBands; ++Index)
    {
        LightBandParams[Index] = FVector4f(0, 0, 0, 0);
        LightBandColors[Index] = FVector4f(0, 0, 0, float(Index + 1));
    }
    if (Style_bUseLightBands && Style_LightBands.Num() >= 2)
    {
        TArray<FDeferredToonLightBand> SortedBands;
        SortedBands.Append(Style_LightBands.GetData(), FMath::Min(Style_LightBands.Num(), MaxLightBands));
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
                : Style_LightBandColorCurve ? Style_LightBandColorCurve->GetLinearColorValue(Band.Value)
                : bLightDriven ? (Index == 0 ? ToonDarkColor : FLinearColor::White)
                : FMath::Lerp(ToonDarkColor, ToonLitColor, Band.Value);
            const float Replacement = bLightDriven ? (Index == 0 ? ShadowColorReplaceWeight : 1.0f)
                : FMath::Lerp(ShadowColorReplaceWeight, LitColorReplaceWeight, Band.Value);
            LightBandParams[Index] = FVector4f(Band.MinResponse, Band.Value, Band.ShadowMappingWeight, FMath::Clamp(Replacement, 0.0f, 1.0f));
            LightBandColors[Index] = FVector4f(Color.R, Color.G, Color.B, float(Index + 1));
        }
    }
    ShadowTextureWeight = Style_ShadowTextureWeight;
    ShadowTextureTiling = Style_ShadowTextureTiling;
    ShadowTextureOffset = Style_ShadowTextureOffset;
    const float Variation = FMath::IsFinite(Style_ShadowTextureVariation)
        ? FMath::Clamp(Style_ShadowTextureVariation, 0.0f, 1.0f) : 0.0f;
    const float SecondaryScale = FMath::IsFinite(Style_ShadowTextureSecondaryScale)
        ? FMath::Clamp(Style_ShadowTextureSecondaryScale, 0.1f, 8.0f) : 1.37f;
    const float SecondaryRotation = FMath::IsFinite(Style_ShadowTextureSecondaryRotation)
        ? FMath::UnwindDegrees(FMath::Fmod(Style_ShadowTextureSecondaryRotation, 360.0f)) : 37.0f;
    float SecondarySin, SecondaryCos;
    FMath::SinCos(&SecondarySin, &SecondaryCos, FMath::DegreesToRadians(SecondaryRotation));
    ShadowTextureVariationParams = FVector4f(SecondaryCos * SecondaryScale, SecondarySin * SecondaryScale, Variation, 0.0f);
    bEnableOutline = Style_bEnableOutline && (OutputMode == 3u || OutputMode == 4u);
    bOutlineSilhouette = Style_bOutlineSilhouette;
    bOutlineDiffuseBands = Style_bOutlineDiffuseBands;
    AdditionalOutlineSources = uint32(Style_AdditionalOutlineSources) & 127u;
    OutlineRealtimeAOStrength = FMath::IsFinite(Style_OutlineRealtimeAOStrength) ? FMath::Clamp(Style_OutlineRealtimeAOStrength, 0.0f, 1.0f) : 1.0f;
    if (OutlineRealtimeAOStrength == 0.0f)
    {
        // A muted AO source must not request the optional layer targets on its own.
        AdditionalOutlineSources &= ~uint32(EDeferredToonOutlineSource::RealtimeAO);
    }
    bStabilizeOutlines = Style_bStabilizeOutlines;
    OutlineBaseColorWidth = FMath::IsFinite(Style_OutlineBaseColorWidth) ? FMath::Clamp(Style_OutlineBaseColorWidth, 0.0f, 4.0f) : 0.5f;
    OutlineBaseColorInkStrength = FMath::IsFinite(Style_OutlineBaseColorInkStrength) ? FMath::Clamp(Style_OutlineBaseColorInkStrength, 0.0f, 4.0f) : 1.0f;
    OutlineBaseColorContrast = FMath::IsFinite(Style_OutlineBaseColorContrast) ? FMath::Clamp(Style_OutlineBaseColorContrast, 0.01f, 1.0f) : 0.2f;
    OutlineTextureContrast = FMath::IsFinite(Style_OutlineTextureContrast) ? FMath::Clamp(Style_OutlineTextureContrast, 0.01f, 1.0f) : 0.15f;
    OutlineWidth = FMath::IsFinite(Style_OutlineWidth) ? FMath::Clamp(Style_OutlineWidth, 0.0f, 4.0f) : 2.0f;
    OutlineOpacity = FMath::IsFinite(Style_OutlineOpacity) ? FMath::Clamp(Style_OutlineOpacity, 0.0f, 1.0f) : 1.0f;
    OutlineDepthThreshold = FMath::IsFinite(Style_OutlineDepthThreshold) ? FMath::Clamp(Style_OutlineDepthThreshold, 0.001f, 0.2f) : 0.02f;
    OutlineColor = Style_OutlineColor;
    for (int32 Channel = 0; Channel < 3; ++Channel)
    {
        OutlineColor.Component(Channel) = FMath::IsFinite(OutlineColor.Component(Channel))
            ? FMath::Clamp(OutlineColor.Component(Channel), 0.0f, 65504.0f) : 0.0f;
    }
    // Resolve on the game thread. Curves never reach the pixel shader. Slots at
    // either end remain stable when a profile changes its number of transitions.
    static_assert(MaxLightBands == FDeferredToonClassPalette::SlotCount);
    if (!LightBandCount && !bLightDriven && ToonLitColor == ToonDarkColor && LitColorReplaceWeight == ShadowColorReplaceWeight
        && ShadowTextureWeight <= 0.0f && ShadowColorVolumeWeight <= 0.0f)
    {
        LightBandColors[1].W = LightBandColors[0].W;
    }
    for (int32 Id = 0; Id < MaterialClassCount; ++Id)
    {
        const FDeferredToonClassPalette* Palette = ClassPalettes[Id];
        FVector4f* Row = LightBandColors.GetData() + Id * MaxLightBands;
        for (int32 Index = 0; Index < MaxLightBands; ++Index)
        {
            Row[Index] = LightBandColors[Index];
            if (uint32(Index) >= LightBandCount) { continue; }
            FVector4f& Entry = Row[Index];
            Entry.W = float(Index + 1);
            if (Palette)
            {
                const auto Blend = [&](const FLinearColor& Target, float Weight)
                {
                    const FVector4f Clean(ChannelValue(Target.R), ChannelValue(Target.G), ChannelValue(Target.B), Entry.W);
                    Entry = FMath::Lerp(Entry, Clean, Unit(Weight));
                };
                if (Index == 0)
                {
                    const FVector4f& Tint = MaterialTints[Id];
                    Blend(FLinearColor(Tint.X, Tint.Y, Tint.Z), Tint.W);
                }
                if (Palette->Curve && Palette->CurveWeight > 0.f)
                {
                    Blend(Palette->Curve->GetLinearColorValue(LightBandParams[Index].Y), Palette->CurveWeight);
                }
                const int32 Slot = uint32(Index + 1) == LightBandCount ? MaxLightBands - 1 : Index;
                if (Palette->Overrides.IsValidIndex(Slot) && Palette->Overrides[Slot].bOverride)
                {
                    const auto& Override = Palette->Overrides[Slot];
                    Blend(Override.Color, Override.Weight);
                }
            }
            // Two globally identical bands may now differ for just one class.
            for (int32 Other = 0; Other < Index; ++Other)
            {
                if ((!bLightDriven || (Other != 0 && LightBandParams[Index].Y == LightBandParams[Other].Y))
                    && Entry.X == Row[Other].X && Entry.Y == Row[Other].Y && Entry.Z == Row[Other].Z
                    && LightBandParams[Index].Z == LightBandParams[Other].Z
                    && LightBandParams[Index].W == LightBandParams[Other].W)
                {
                    Entry.W = Row[Other].W;
                    break;
                }
            }
        }
    }
    DebugView = static_cast<uint8>(Component->DebugView);
    bUseStyleProfile = Style_StyleSource == EDeferredToonStyleSource::StyleProfile &&
        Style_StyleProfile != nullptr && Style_StyleProfile->Layers.Num() > 0;
    bUseInlineStyleLayers = Style_StyleSource == EDeferredToonStyleSource::InlineLayers &&
        Style_StyleLayers.Num() > 0;
    const TArray<FDeferredToonStyleInputLayer>* AuthoredLayers = nullptr;
    if (bUseStyleProfile)
    {
        AuthoredLayers = &Style_StyleProfile->Layers;
    }
    else if (bUseInlineStyleLayers)
    {
        AuthoredLayers = &Style_StyleLayers;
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
        LightingColorSamples[Index] = Style_LightingColorCurve ? Style_LightingColorCurve->GetLinearColorValue(SampleTime) : FLinearColor::White;
    }
    // Texture reference initialization is queued before component registration.
    // Acquire the handles on the render thread, before the proxy enters the scene.
    const FTextureReference* Shadow = Style_ShadowTexture ? &Style_ShadowTexture->TextureReference : nullptr;
    const FTextureReference* Volume = Style_ShadowColorVolume ? &Style_ShadowColorVolume->TextureReference : nullptr;
    if (Shadow || Volume)
    {
        ENQUEUE_RENDER_COMMAND(InitDeferredToonTextureReferences)(
            [this, Shadow, Volume](FRHICommandListImmediate&)
            {
                if (Shadow) { ShadowTextureReference = Shadow->TextureReferenceRHI; }
                if (Volume) { ShadowColorVolumeReference = Volume->TextureReferenceRHI; }
            });
    }
}

FDeferredToonVolumeSceneProxy::~FDeferredToonVolumeSceneProxy() = default;

static FRHITexture* ResolveToonTexture(const FTextureReferenceRHIRef& Reference, ETextureDimension Dimension)
{
    FRHITexture* Texture = Reference ? Reference->GetReferencedTexture() : nullptr;
    return Texture && Texture != FRHITextureReference::GetDefaultTexture() && Texture->GetDesc().Dimension == Dimension
        ? Texture : nullptr;
}

FRHITexture* FDeferredToonVolumeSceneProxy::GetShadowTextureRHI() const
{
    return ResolveToonTexture(ShadowTextureReference, ETextureDimension::Texture2D);
}

FRHITexture* FDeferredToonVolumeSceneProxy::GetShadowColorVolumeRHI() const
{
    return ResolveToonTexture(ShadowColorVolumeReference, ETextureDimension::Texture3D);
}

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
