#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Components/DeferredToonVolumeComponent.h"
#include "DeferredToonShadingProfile.generated.h"

// Full production shading settings; the older StyleProfile remains a layer stack.
UCLASS(BlueprintType, meta=(DisplayName="Deferred Toon Shading Profile"))
class ENGINE_API UDeferredToonShadingProfile : public UDataAsset
{
    GENERATED_BODY()
public:
    // Existing profiles leave distance selection on each component until explicitly enabled.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Distance LOD", meta=(DisplayName="Override Distance Tiers", ToolTip="Use this policy on all linked region volumes. Uncheck to restore each volume's own distance settings. Ordered overlays do not use distance tiers."))
    bool bOverrideDistanceTiers = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Distance LOD", meta=(DisplayName="Distance Tier Mode", EditCondition="bOverrideDistanceTiers", ToolTip="Inherit uses the level profile or console distances. Disabled keeps full near detail. Automatic uses camera-to-surface distances. Fixed applies one tier throughout all linked regions."))
    EDeferredToonDistanceMode DistanceTierMode = EDeferredToonDistanceMode::Inherit;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Distance LOD", meta=(DisplayName="Middle Start Distance", Units="m", ClampMin="0", EditCondition="bOverrideDistanceTiers && DistanceTierMode == EDeferredToonDistanceMode::Automatic", EditConditionHides))
    float MiddleStartMeters = 15.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Distance LOD", meta=(DisplayName="Far Start Distance", Units="m", ClampMin="0", EditCondition="bOverrideDistanceTiers && DistanceTierMode == EDeferredToonDistanceMode::Automatic", EditConditionHides))
    float FarStartMeters = 40.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Distance LOD", meta=(DisplayName="Silhouette Start Distance", Units="m", ClampMin="0", EditCondition="bOverrideDistanceTiers && DistanceTierMode == EDeferredToonDistanceMode::Automatic", EditConditionHides))
    float SilhouetteStartMeters = 80.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Distance LOD", meta=(DisplayName="Fixed Tier", EditCondition="bOverrideDistanceTiers && DistanceTierMode == EDeferredToonDistanceMode::Fixed", EditConditionHides))
    EDeferredToonDistanceTier FixedDistanceTier = EDeferredToonDistanceTier::Near;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Enable Outline", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose", EditConditionHides, ToolTip="Outline visible geometry and selected stylized layer boundaries after volume shading. Enable Base Color Boundaries to outline printed material details."))
    bool bEnableOutline = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Outline Color", HideAlphaChannel, EditCondition="bEnableOutline", EditConditionHides, ToolTip="With TSR, display-linear ink is composed after post processing using temporally reconstructed coverage. Black stays black at full coverage. Other AA methods retain the pre-tonemap path."))
    FLinearColor OutlineColor = FLinearColor(0.015f, 0.01f, 0.008f, 1.0f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Line Width", ClampMin="0.0", ClampMax="4.0", UIMin="0.0", UIMax="4.0", Delta="0.05", EditCondition="bEnableOutline", EditConditionHides, ToolTip="Target width in display pixels (0-4). Base color boundaries have a separate width. Fractional widths use partial pixel coverage."))
    float OutlineWidth = 2.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Outline Opacity", ClampMin="0.0", ClampMax="1.0", EditCondition="bEnableOutline", EditConditionHides))
    float OutlineOpacity = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Silhouette", EditCondition="bEnableOutline", EditConditionHides, ToolTip="Depth discontinuities, on the foreground side. Does not detect coplanar object IDs or normal-map detail."))
    bool bOutlineSilhouette = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Diffuse Band Boundaries", EditCondition="bEnableOutline", EditConditionHides, ToolTip="Compare actual diffuse region labels. Identical mapping configurations share a label. Box boundaries are excluded."))
    bool bOutlineDiffuseBands = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Additional Boundaries", Bitmask, BitmaskEnum="/Script/Engine.EDeferredToonOutlineSource", EditCondition="bEnableOutline", EditConditionHides, ToolTip="Select boundaries from base color or styled layers. Inactive, missing or zero-strength layers do not contribute."))
    int32 AdditionalOutlineSources = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Stabilize Outlines", EditCondition="bEnableOutline", EditConditionHides, ToolTip="Reproject and clamp short outline coverage history before the main temporal upscaler. Disabling this does not disable TSR reconstruction. Does not freeze changing AO or reflections."))
    bool bStabilizeOutlines = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", AdvancedDisplay, meta=(DisplayName="Texture Edge Contrast", ClampMin="0.01", ClampMax="1.0", EditCondition="bEnableOutline", EditConditionHides, ToolTip="Relative RGB contrast required between mapped shadow-texture samples. Higher values suppress small texture detail."))
    float OutlineTextureContrast = 0.15f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Base Color Edge Width", ClampMin="0.0", ClampMax="4.0", EditCondition="bEnableOutline", EditConditionHides))
    float OutlineBaseColorWidth = 0.5f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Base Color Edge Contrast", ClampMin="0.01", ClampMax="1.0", EditCondition="bEnableOutline", EditConditionHides))
    float OutlineBaseColorContrast = 0.2f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", meta=(DisplayName="Base Color Ink Strength", ClampMin="0.0", ClampMax="4.0", Delta="0.05", EditCondition="bEnableOutline", EditConditionHides, ToolTip="At 1 use the original coverage. Higher values concentrate ink on the darker side of printed edges without increasing their sampling radius."))
    float OutlineBaseColorInkStrength = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", AdvancedDisplay, meta=(DisplayName="Depth Tolerance", ClampMin="0.001", ClampMax="0.2", EditCondition="bEnableOutline", EditConditionHides, ToolTip="Relative inverse-depth discontinuity after continuous slope compensation. Increase to reject small depth differences."))
    float OutlineDepthThreshold = 0.02f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", AdvancedDisplay, meta=(DisplayName="Shadow Volume Texture (3D)", DisplayPriority="4", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite", EditConditionHides))
    TObjectPtr<UVolumeTexture> ShadowColorVolume = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", AdvancedDisplay, meta=(ClampMin="0.0", ClampMax="1.0", UIMin="0.0", UIMax="1.0", DisplayName="Volume Texture Blend", DisplayPriority="5", EditCondition="ShadowColorVolume != nullptr && ((OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite)", EditConditionHides))
    float ShadowColorVolumeWeight = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Palette", meta=(DisplayName="Light Endpoint Curve", DisplayPriority="1", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::NativeComposite || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose", EditConditionHides, ToolTip="Toon Recompose: only the color at time 1 is used; empty means white. Without a band palette, intermediate colors blend between the two endpoints. Scene Color Tint samples the full curve."))
    TObjectPtr<UCurveLinearColor> LightingColorCurve = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Palette", meta=(DisplayName="Shadow Endpoint Curve", DisplayPriority="2", ToolTip="Only the color at time 1 is used; empty means black. Without a band palette, intermediate colors blend from this shadow endpoint to the light endpoint."))
    TObjectPtr<UCurveLinearColor> ShadowColorCurve = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Output", meta=(DisplayName="Output Mode", DisplayPriority="1", ToolTip="Direct Light Grade processes native direct diffuse. Toon Recompose outputs the palette with optional material color. Scene Color Tint and Style Layers Preview are auxiliary modes."))
    EDeferredToonVolumeOutputMode OutputMode = EDeferredToonVolumeOutputMode::NativeComposite;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Palette", meta=(ClampMin="0.0", ClampMax="1.0", ToolTip="0 uses pure authored replacement colors; 1 multiplies replacement colors/textures by material Base Color.", DisplayName="Material Color Influence", DisplayPriority="5", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose || OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade)", EditConditionHides))
    float BaseColorWeight = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Material Response", meta=(DisplayName="Separate Lit and Shadow Base Color", DisplayPriority="0", ToolTip="Split direct diffuse only. Unchecked keeps Material Color Influence as the default for both bands."))
    bool bSeparateBaseColorWeights = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Material Response", meta=(DisplayName="Lit Base Color Influence", DisplayPriority="1", ClampMin="0", ClampMax="1", EditCondition="bSeparateBaseColorWeights", EditConditionHides))
    float LitBaseColorWeight = 1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Material Response", meta=(DisplayName="Shadow Base Color Influence", DisplayPriority="2", ClampMin="0", ClampMax="1", EditCondition="bSeparateBaseColorWeights", EditConditionHides))
    float ShadowBaseColorWeight = 1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Material Response", meta=(DisplayName="Infer Untagged Material Classes", DisplayPriority="3", ToolTip="When no explicit class is present, infer two-sided foliage, skin and metallic surfaces."))
    bool bInferMaterialClasses = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Material Response", meta=(DisplayPriority="4", TitleProperty="MaterialClass", ToolTip="Direct Light Grade and Toon Recompose. Matched classes override both influence values even if the default split is off. Last matching entry wins."))
    TArray<FDeferredToonMaterialResponse> MaterialResponses;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Advanced", meta=(ClampMin="0.001", ClampMax="1.0", ToolTip="Cutoff for the separate artistic Shadow Channel override. At or above this value, select the dark band (first band when using multiple levels).", DisplayName="Artistic Shadow Override Threshold", DisplayPriority="0", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite", EditConditionHides))
    float ToonShadowThreshold = 0.5f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Bands", meta=(ClampMin="0.0", UIMax="10.0", ToolTip="Two-band compatibility threshold. With Light Bands enabled, use their Min Response values instead. Debug 23/24/25 retain this binary reference.", DisplayName="Two-Band Threshold", DisplayPriority="1"))
    float EffectiveLightThreshold = 0.1f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Bands", meta=(ToolTip="Enable 2-8 discrete bands for Direct Light Grade and Toon Recompose. Disabled/invalid arrays retain the two-band selector.", DisplayName="Use Multiple Bands", DisplayPriority="0", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose)", EditConditionHides))
    bool bUseLightBands = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Bands", meta=(EditConditionHides, TitleProperty="Starts at {MinResponse} / Level {Value}", ToolTip="First 8 entries are used, sorted by Min Response. Equal thresholds: later entry wins. At least 2 entries required.", DisplayName="Bands", DisplayPriority="2", EditCondition="bUseLightBands && (OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose)"))
    TArray<FDeferredToonLightBand> LightBands;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Palette", meta=(EditConditionHides, DisplayName="Band Palette Curve", DisplayPriority="0", EditCondition="bUseLightBands && (OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose)", ToolTip="Optional palette sampled at each band Level. Empty: use lamp color on lit Direct Light Grade bands, or blend endpoints in Toon Recompose. An individual band color overrides both."))
    TObjectPtr<UCurveLinearColor> LightBandColorCurve = nullptr;

    // Kept for serialization of earlier volume settings.
    UPROPERTY(BlueprintReadWrite, Category="Toon Palette")
    float LitColorReplaceWeight = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Palette", meta=(ClampMin="0.0", ClampMax="1.0", EditConditionHides, DisplayName="Shadow Color Replacement", DisplayPriority="4", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", ToolTip="0 tints original direct diffuse; 1 replaces it with the target color, even in fully dark regions."))
    float ShadowColorReplaceWeight = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Output", meta=(ClampMin="0.0", ClampMax="1.0", EditConditionHides, DisplayName="Keep Other Lighting", DisplayPriority="3", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", ToolTip="Weights only lighting not controlled separately. Independent emissive, indirect diffuse, environment reflections and Hard Single Band direct specular use their own controls even at zero. At one, remaining native lighting is retained. This can change the visible palette colors."))
    float OtherLightingWeight = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Adjust Environment Reflections Separately", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Extract supported native indirect specular from Other Lighting and control it independently. Works with Keep Other Lighting at zero. Missing exports retain the original residual behavior; view 81 shows availability. Does not enable reflections on materials where the native shader suppresses them."))
    bool bOverrideIndirectSpecular = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Reflection Intensity", ClampMin="0.0", UIMax="4.0", EditCondition="bOverrideIndirectSpecular && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="0 removes the extracted environment reflection; 1 preserves its native contribution. Independent of indirect diffuse, its AO controls and Keep Other Lighting. Native material/F0 and reflected colors are preserved. UE exposure and tonemapping still apply."))
    float IndirectSpecularIntensity = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Only ToonReflection Components", EditCondition="bOverrideIndirectSpecular && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Keep environment reflections on mesh components or projected decals with the Component Tag ToonReflection. Tag the water DecalComponent, leaving its ground mesh untagged: decal opacity determines coverage. Actor Tags do not count. Untagged objects can still appear in reflections. Supports opaque/masked deferred receivers; unsupported surfaces retain the previous behavior. View 82 previews combined coverage (gray means partial decal opacity)."))
    bool bOnlyTaggedReflections = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Reflection Style", EditCondition="bOverrideIndirectSpecular && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Native preserves the previous output exactly. Hard Bands simplifies the completed reflection, then quantizes its brightness while preserving the filtered RGB ratios. Applies to screen and offscreen contributions already present in the export. Does not relight reflected objects or change Lumen GI. Views 83/84 preview color/bands before intensity and receiver masking."))
    EDeferredToonReflectionStyle ReflectionStyle = EDeferredToonReflectionStyle::Native;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Stabilize Reflection Bands", EditCondition="bOverrideIndirectSpecular && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade && ReflectionStyle != EDeferredToonReflectionStyle::Native", EditConditionHides, ToolTip="Stabilize continuous reflection brightness before hard bands, with discrete hysteresis. Rejects changed surfaces and large color/motion changes; does not reuse final scene colors or modify Lumen GI. Disable for the stateless comparison. Adds a pass and per-view/per-volume history textures. View 85 shows accepted history."))
    bool bStabilizeReflections = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Detail Simplification Radius", ClampMin="0.0", ClampMax="8.0", UIMax="4.0", EditCondition="bOverrideIndirectSpecular && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade && ReflectionStyle != EDeferredToonReflectionStyle::Native", EditConditionHides, ToolTip="Filter radius in input-render pixels, before hard bands. 0 disables filtering; start at 2. Protects receiver depth/normal/roughness boundaries, tag coverage and strong color edges. This has no reflected-object geometry and cannot perfectly preserve its silhouettes. Larger radii can erase thin details."))
    float ReflectionDetailRadius = 2.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Brightness Bands", ClampMin="2", ClampMax="8", EditCondition="bOverrideIndirectSpecular && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade && ReflectionStyle == EDeferredToonReflectionStyle::HardBands", EditConditionHides, ToolTip="2 to 8 hard luminance levels including zero. Levels are evenly spaced in square-root brightness to retain dark detail. Hue stays continuous: this is not a fixed RGB palette. Temporal AA and final composition can soften boundaries."))
    int32 ReflectionBandCount = 4;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Top Band Luminance", ClampMin="0.0001", ClampMax="65504.0", UIMin="0.01", UIMax="2.0", EditCondition="bOverrideIndirectSpecular && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade && ReflectionStyle == EDeferredToonReflectionStyle::HardBands", EditConditionHides, ToolTip="Scene-linear reflection luminance mapped to the top band, after undoing pre-exposure. Start at 1; lower this if dim reflections all fall into the zero band. Higher values spread thresholds farther apart. Reflection Intensity is applied after band selection; exposure and tonemapping still affect display."))
    float ReflectionBandRange = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Light/Dark Threshold", ClampMin="0.0001", ClampMax="16376.0", UIMin="0.001", UIMax="1.0", EditCondition="bOverrideIndirectSpecular && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade && ReflectionStyle == EDeferredToonReflectionStyle::TwoTone", EditConditionHides, ToolTip="Scene-linear reflected-content luminance before receiver Fresnel/F0, after filtering and undoing pre-exposure. Higher values enlarge the dark region. Thresholds may exceed 1 for HDR content. Lit pixels keep the current filtered reflection RGB; this threshold does not set output brightness. Stabilization adds hysteresis around the boundary."))
    float ReflectionTwoToneThreshold = 0.1f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Reflections", meta=(DisplayName="Dark Reflection Color", HideAlphaChannel, EditCondition="bOverrideIndirectSpecular && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade && ReflectionStyle == EDeferredToonReflectionStyle::TwoTone", EditConditionHides, ToolTip="Scene-linear dark reflected-content color, multiplied by the receiver reflection response. Lit reflections retain their filtered original RGB. Clear coat or missing classifier data retains native reflections. Final intensity, receiver mask, exposure and tonemapping still apply. Missing or zero reflection data stays zero."))
    FLinearColor ReflectionDarkColor = FLinearColor(0.015f, 0.025f, 0.04f, 1.0f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Emissive", meta=(DisplayName="Adjust Emissive Separately", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Keep material emission independently of Other Lighting. Supports opaque/masked traditional GBuffer and Nanite materials, including Unlit. Missing data retains the original behavior. Does not change the light emitted into Lumen GI or reflections."))
    bool bOverrideEmissive = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Emissive", meta=(DisplayName="Emissive Intensity", ClampMin="0.0", UIMax="4.0", EditCondition="bOverrideEmissive && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="0 removes the extracted visible emission; 1 preserves its native HDR color and intensity. No extra BaseColor or light color multiplication. Bloom and exposure still apply downstream. Transparent, water, sky, Hair, separate SSS and Substrate are not supported."))
    float EmissiveIntensity = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Specular", meta=(DisplayName="Highlight Style", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Native preserves the original path. Hard bands use native visible direct specular for selection. With Toon Specular Color, blend the composed surface without direct specular toward the material color. Without that node, retain additive box coloring. At full material weight, the endpoint replaces all composed surface lighting."))
    EDeferredToonDirectSpecularStyle DirectSpecularStyle = EDeferredToonDirectSpecularStyle::Native;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Specular", meta=(DisplayName="Highlight Threshold", ClampMin="0.0", UIMax="1.0", EditCondition="DirectSpecularStyle == EDeferredToonDirectSpecularStyle::HardSingleBand && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Hard threshold of scene-linear native visible specular luminance. Higher values shrink the highlight; zero light never creates a highlight. Not normalized. Material roughness, normals, camera and lights still determine its shape. View 31 previews the mask."))
    float DirectSpecularThreshold = 0.1f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Specular", meta=(DisplayName="Highlight Bands", TitleProperty="{MinHighlight} / {OutputLevel}", EditCondition="DirectSpecularStyle == EDeferredToonDirectSpecularStyle::HardMultiBand && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Up to 8 bands; sorted by threshold, inclusive lower bounds. Equal thresholds use the last entry. Below the first threshold or at zero light, output is zero. Empty array falls back to the single-band threshold."))
    TArray<FDeferredToonSpecularBand> DirectSpecularBands = { FDeferredToonSpecularBand(0.1f, 0.3f), FDeferredToonSpecularBand(0.3f, 0.6f), FDeferredToonSpecularBand(0.6f, 1.0f) };

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Specular", meta=(DisplayName="Fallback Color Source (No Material Node)", EditCondition="DirectSpecularStyle != EDeferredToonDirectSpecularStyle::Native && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Only used without a valid Toon Specular Color node. Material & Light Color preserves native specular chroma; Fixed Color uses the box color. A valid material node always supplies its own endpoint, including black. Does not change selection."))
    EDeferredToonDirectSpecularColorMode DirectSpecularColorMode = EDeferredToonDirectSpecularColorMode::NativeChroma;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Specular", meta=(DisplayName="Fallback Tint / Color (No Material Node)", HideAlphaChannel, EditCondition="DirectSpecularStyle != EDeferredToonDirectSpecularStyle::Native && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Only used without a valid material highlight-color node. Tints native chroma or supplies the fixed additive color. Materials with a node ignore this color. UE exposure and tonemapping still apply to both paths."))
    FLinearColor DirectSpecularColor = FLinearColor::White;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Specular", meta=(DisplayName="Highlight Strength", ClampMin="0.0", UIMax="4.0", EditCondition="DirectSpecularStyle != EDeferredToonDirectSpecularStyle::Native && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="With a material color node, blend weight is saturate(band level * strength): 0 keeps the surface without direct specular; 1 uses the band level; higher values reach the endpoint sooner. Without a node this scales additive highlight brightness. Does not change the native selection mask."))
    float DirectSpecularIntensity = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Indirect", meta=(DisplayName="Adjust Indirect Diffuse", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Extract supported Lumen or dynamic sky diffuse from Other Lighting and control it independently. Does not change direct-light bands. Unsupported pixels retain the old composition."))
    bool bOverrideIndirectDiffuse = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Indirect", meta=(DisplayName="Intensity", ClampMin="0.0", UIMax="4.0", EditCondition="bOverrideIndirectDiffuse && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="1 preserves native indirect intensity; 0 removes the extracted indirect layer. Independent AO Two-Tone still attenuates direct diffuse when this is zero."))
    float IndirectDiffuseIntensity = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Indirect", meta=(DisplayName="Color", HideAlphaChannel, EditCondition="bOverrideIndirectDiffuse && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="In Hard Two-Tone this is the fixed lit-band color. Otherwise scene-linear tint or replacement color. White is neutral when Color Replacement is zero. Final UE exposure and tonemapping still apply."))
    FLinearColor IndirectDiffuseColor = FLinearColor::White;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Indirect", meta=(DisplayName="Color Replacement", ClampMin="0.0", ClampMax="1.0", EditCondition="bOverrideIndirectDiffuse && IndirectDiffuseStyle == EDeferredToonIndirectDiffuseStyle::ColorGrade && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="0 multiplies native indirect by Color; 1 replaces it with Color, including zero-GI surfaces. Material Base Color Influence affects replacement only."))
    float IndirectDiffuseColorReplaceWeight = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Indirect", meta=(DisplayName="Shading Style", DisplayPriority="1", EditCondition="bOverrideIndirectDiffuse && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Color Grade preserves the existing tint/replacement. Hard Two-Tone outputs only the lit or dark color, without native intensity gradients inside each band."))
    EDeferredToonIndirectDiffuseStyle IndirectDiffuseStyle = EDeferredToonIndirectDiffuseStyle::ColorGrade;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Indirect", meta=(DisplayName="Two-Tone Threshold", ClampMin="0.0", UIMax="1.0", EditCondition="bOverrideIndirectDiffuse && IndirectDiffuseStyle == EDeferredToonIndirectDiffuseStyle::TwoTone && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Hard threshold of scene-linear indirect diffuse luminance before authored intensity. AO Two-Tone grades the captured before-AO lighting, then applies its independent mask after grading; other AO modes retain their existing adjustment order. This input includes material color: dark materials may select the dark band. Zero light always selects dark. Not normalized; HDR values may exceed 1."))
    float IndirectDiffuseThreshold = 0.1f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Indirect", meta=(DisplayName="Dark Color", HideAlphaChannel, EditCondition="bOverrideIndirectDiffuse && IndirectDiffuseStyle == EDeferredToonIndirectDiffuseStyle::TwoTone && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Fixed scene-linear dark-band color. Existing Color supplies the lit band. Two-Tone ignores material color influence and color replacement; UE exposure and temporal antialiasing still apply."))
    FLinearColor IndirectDiffuseDarkColor = FLinearColor::Black;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Screen Space AO", meta=(DisplayName="Real-Time AO Mode", DisplayPriority="0", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", ToolTip="Stylize native SSAO on non-Lumen views. Disabled, zero strength or missing SSAO restores the independent AO settings. View 55 shows the input and 51 the resulting band."))
    EDeferredToonScreenSpaceAOMode ScreenSpaceAOMode = EDeferredToonScreenSpaceAOMode::Disabled;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Screen Space AO", meta=(DisplayName="Real-Time AO Threshold", DisplayPriority="1", ClampMin="0.0", ClampMax="1.0", EditCondition="ScreenSpaceAOMode != EDeferredToonScreenSpaceAOMode::Disabled && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Lower visibility selects the dark band. Raise to grow its coverage. Stable masks with the same threshold share one history per view."))
    float ScreenSpaceAOThreshold = 0.62f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Screen Space AO", meta=(DisplayName="Real-Time AO Strength", DisplayPriority="2", ClampMin="0.0", ClampMax="1.0", EditCondition="ScreenSpaceAOMode != EDeferredToonScreenSpaceAOMode::Disabled && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Blend graded diffuse toward the AO target in occluded areas. 0.35 keeps 65 percent of the diffuse. Excludes highlights, reflections and emission."))
    float ScreenSpaceAOStrength = 0.35f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Screen Space AO", meta=(DisplayName="AO Palette Weight", DisplayPriority="3", ClampMin="0.0", ClampMax="1.0", EditCondition="ScreenSpaceAOMode != EDeferredToonScreenSpaceAOMode::Disabled && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="0 keeps black attenuation. 1 uses the material shadow target on the brightest band and the deep color on the darkest band. AO strength controls the blend."))
    float ScreenSpaceAOColorWeight = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Screen Space AO", meta=(DisplayName="Deep AO Color", DisplayPriority="4", HideAlphaChannel, EditCondition="ScreenSpaceAOColorWeight > 0.0 && ScreenSpaceAOMode != EDeferredToonScreenSpaceAOMode::Disabled && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Scene-linear contact shadow target shared by all material classes in the darkest band. The result is limited to avoid brightening the surface."))
    FLinearColor ScreenSpaceAODeepColor = FLinearColor(0.010f, 0.008f, 0.024f, 1.0f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Screen Space AO", meta=(DisplayName="Realtime AO Outline Strength", DisplayPriority="5", ClampMin="0.0", ClampMax="1.0", Delta="0.01", ToolTip="Coverage of the Realtime AO outline source, including the hard SkyLight fallback. Uses the common outline width and ink. Does not change AO shading or material AO."))
    float OutlineRealtimeAOStrength = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Occlusion", meta=(DisplayName="Occlusion Control", DisplayPriority="0", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Adjust dynamic SkyLight occlusion when available. Real-Time AO takes precedence when active. Material AO is independent. Lumen GI retains native occlusion."))
    EDeferredToonIndirectOcclusionMode IndirectOcclusionMode = EDeferredToonIndirectOcclusionMode::Native;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Material AO", meta=(DisplayName="Material AO Mode", DisplayPriority="0", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Adds an independent artistic attenuation from the material Ambient Occlusion input to graded direct + indirect diffuse and direct highlights, including material highlight endpoints. Works at zero indirect intensity. Native GI/reflection AO is retained, so enabling this can add darkening. No real-time AO filtering/history is used. Unsupported surfaces are neutral. Views 14/15/16 show raw input/applied attenuation/availability."))
    EDeferredToonMaterialOcclusionMode MaterialOcclusionMode = EDeferredToonMaterialOcclusionMode::Disabled;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Material AO", meta=(DisplayName="Material AO Strength", DisplayPriority="1", ClampMin="0.0", ClampMax="1.0", EditCondition="MaterialOcclusionMode != EDeferredToonMaterialOcclusionMode::Disabled && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="0 disables the additional material attenuation; 1 fully applies the grayscale or binary material mask to diffuse and direct highlights. Highlight bands stay unchanged. Does not remove material AO embedded in native GI, or attenuate environment reflections and emission."))
    float MaterialOcclusionStrength = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Material AO", meta=(DisplayName="Material AO Threshold", DisplayPriority="2", ClampMin="0.0", ClampMax="1.0", EditCondition="MaterialOcclusionMode == EDeferredToonMaterialOcclusionMode::HardTwoTone && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Material AO below this threshold is occluded; equality is unoccluded. Higher values increase coverage. Binary classification has no soft transition; strength controls how dark the occluded level is."))
    float MaterialOcclusionThreshold = 0.5f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Occlusion", meta=(DisplayName="Occlusion Strength", DisplayPriority="1", ClampMin="0.0", ClampMax="1.0", EditCondition="(IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::Unified || IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::HardTwoTone) && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="AO Two-Tone: independently attenuates graded direct + indirect diffuse after color replacement and banding. 1 removes diffuse in occluded regions; 0 removes the selected AO. Works with indirect intensity or Other Lighting Weight at zero, without enabling indirect grading. Specular, environment reflections and emission are not attenuated. Unified strength retains its indirect-only meaning: 1 preserves native AO; 0 restores before-AO indirect lighting. Missing AO data is neutral."))
    float IndirectOcclusionStrength = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Occlusion", meta=(DisplayName="AO Two-Tone Threshold", DisplayPriority="2", ClampMin="0.0", ClampMax="1.0", EditCondition="IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::HardTwoTone && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Native AO visibility below this threshold selects occlusion; equality is unoccluded. Higher values grow the occluded region. Restores captured indirect diffuse before AO, grades it, then applies a two-level scalar attenuation to combined direct and indirect diffuse. Does not quantize GI brightness or color. Use view 51 to inspect the binary mask."))
    float IndirectOcclusionThreshold = 0.8f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Occlusion", AdvancedDisplay, meta=(DisplayName="Adjust Sky Occlusion Separately", EditCondition="IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::Legacy && bOverrideIndirectDiffuse && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="SkyLight only. Lumen and unsupported pixels keep their original diffuse result. Enable independent indirect diffuse first."))
    bool bOverrideSkyOcclusion = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Occlusion", AdvancedDisplay, meta=(DisplayName="Occlusion Strength", ClampMin="0.0", ClampMax="1.0", EditCondition="IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::Legacy && bOverrideSkyOcclusion && bOverrideIndirectDiffuse && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="1 preserves native sky occlusion; 0 restores sky diffuse before local AO, bent-normal redirection and occlusion tint. Cloud shadowing remains."))
    float SkyOcclusionStrength = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Occlusion", AdvancedDisplay, meta=(DisplayName="Occlusion Color", HideAlphaChannel, EditCondition="IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::Legacy && bOverrideSkyOcclusion && bOverrideIndirectDiffuse && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Scene-linear replacement color for the occluded portion of indirect diffuse. Does not tint direct light or reflections."))
    FLinearColor SkyOcclusionColor = FLinearColor::Black;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Occlusion", AdvancedDisplay, meta=(DisplayName="Color Replacement", ClampMin="0.0", ClampMax="1.0", EditCondition="IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::Legacy && bOverrideSkyOcclusion && bOverrideIndirectDiffuse && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="0 preserves graded indirect color. 1 applies Occlusion Color weighted by native combined sky occlusion and Occlusion Strength. White AO pixels remain unchanged."))
    float SkyOcclusionColorReplaceWeight = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", meta=(DisplayName="Shadow Texture (2D)", DisplayPriority="0", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite", EditConditionHides, ToolTip="Optional box-local triplanar texture. Each band controls its texture influence; in two-band mode it affects the shadow region."))
    TObjectPtr<UTexture2D> ShadowTexture = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", meta=(ClampMin="0.0", ClampMax="1.0", ToolTip="Blend texture RGB into the shadow target color, also weighted by texture alpha.", DisplayName="Texture Blend", DisplayPriority="1", EditCondition="ShadowTexture != nullptr && ((OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite)", EditConditionHides))
    float ShadowTextureWeight = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", meta=(ToolTip="Repeats per box projection. Triplanar projections avoid stretched side walls.", DisplayName="Texture Tiling", DisplayPriority="2", EditCondition="ShadowTexture != nullptr && ((OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite)", EditConditionHides))
    FVector2D ShadowTextureTiling = FVector2D(1.0, 1.0);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", meta=(ToolTip="UV offset shared by box-local triplanar projections.", DisplayName="Texture Offset", DisplayPriority="3", EditCondition="ShadowTexture != nullptr && ((OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite)", EditConditionHides))
    FVector2D ShadowTextureOffset = FVector2D::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", AdvancedDisplay, meta=(DisplayName="Region Texture Origin", Units="cm", ToolTip="Shared world-space center of region texture mapping. Region mode only; moving a box does not move the pattern."))
    FVector RegionTextureOrigin = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", AdvancedDisplay, meta=(DisplayName="Region Texture Rotation", ToolTip="World rotation shared by region 2D triplanar and 3D texture coordinates. Legacy overlays retain box-local mapping."))
    FRotator RegionTextureRotation = FRotator::ZeroRotator;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", AdvancedDisplay, meta=(DisplayName="Region Texture Size", Units="cm", ClampMin="1.0", ToolTip="World size of one texture repeat before Texture Tiling. 3D color volumes clamp to this domain centered on Region Texture Origin. Region mode only."))
    FVector RegionTextureSize = FVector(1000.0);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", meta=(DisplayName="Texture Variation Coverage", ClampMin="0.0", ClampMax="1.0", DisplayPriority="4", EditCondition="ShadowTexture != nullptr && (OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite)", EditConditionHides, ToolTip="Choose the brighter complete color from two scaled, rotated samples. 0 uses the original sample; 1 selects the brighter sample everywhere. Intermediate values enable selection over stable low-frequency regions, without blending colors or quantizing a palette. Transparent samples cannot replace visible colors. Does not change which light bands accept the texture. Adds up to three texture samples per pixel."))
    float ShadowTextureVariation = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", AdvancedDisplay, meta=(DisplayName="Secondary Texture Scale", ClampMin="0.1", ClampMax="8.0", UIMax="4.0", DisplayPriority="5", EditCondition="ShadowTexture != nullptr && ShadowTextureVariation > 0.0 && (OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite)", EditConditionHides, ToolTip="Relative tiling of the second sample. A non-integer scale helps hide repetition; larger values make secondary shapes smaller."))
    float ShadowTextureSecondaryScale = 1.37f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", AdvancedDisplay, meta=(DisplayName="Secondary Texture Rotation", Units="deg", UIMin="-180.0", UIMax="180.0", DisplayPriority="6", EditCondition="ShadowTexture != nullptr && ShadowTextureVariation > 0.0 && (OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite)", EditConditionHides, ToolTip="Rotation of the second sample within each box-local projection. Applied in texture space, independent of camera movement."))
    float ShadowTextureSecondaryRotation = 37.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Style Lab", meta=(DisplayName="Layer Source", DisplayPriority="0", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::Replace", EditConditionHides))
    EDeferredToonStyleSource StyleSource = EDeferredToonStyleSource::StyleProfile;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Style Lab", meta=(EditConditionHides, DisplayName="Layer Profile", DisplayPriority="1", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::Replace"))
    TObjectPtr<UDeferredToonStyleProfile> StyleProfile = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Style Lab", meta=(EditConditionHides, TitleProperty="InputId", DisplayName="Input Layers", DisplayPriority="2", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::Replace"))
    TArray<FDeferredToonStyleInputLayer> StyleLayers;

    DECLARE_MULTICAST_DELEGATE(FOnShadingChanged);
    FOnShadingChanged OnShadingChanged;

    // Copy the effective style, without bounds, identity, debug or blend controls.
    UFUNCTION(BlueprintCallable, Category="Toon Shared Style")
    void CopyFromVolume(const UDeferredToonVolumeComponent* Volume);

    // Call after programmatic edits. Editor property edits/Undo notify automatically.
    UFUNCTION(BlueprintCallable, Category="Toon Shared Style")
    void NotifyShadingChanged();
#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
    virtual void PostEditUndo() override;
#endif
};
