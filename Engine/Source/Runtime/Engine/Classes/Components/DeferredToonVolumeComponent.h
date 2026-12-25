#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Engine/DeferredToonStyleProfile.h"
#include "DeferredToonMaterialClass.h"
#include "DeferredToonVolumeComponent.generated.h"

class UCurveFloat;
class UCurveLinearColor;
class UCurveBase;
class UVolumeTexture;
class UTexture2D; // [DeferredToon] Optional 2D shadow color mapping.
class FDeferredToonVolumeSceneProxy;
class UDeferredToonShadingProfile;

// Opt-in: old serialized volumes keep their ordered overlay behavior.
UENUM(BlueprintType)
enum class EDeferredToonVolumeComposition : uint8
{
    OrderedOverlay = 0 UMETA(DisplayName="Ordered Overlay (Legacy)"),
    Region = 1 UMETA(DisplayName="Region (Shared Coverage)"),
};

UENUM(BlueprintType)
enum class EDeferredToonDistanceMode : uint8
{
    Inherit,
    Disabled,
    Automatic,
    Fixed,
};

UENUM(BlueprintType)
enum class EDeferredToonDistanceTier : uint8
{
    Near,
    Middle,
    Far,
    Silhouette,
};

// [DeferredToon] A discrete lighting interval, independent of material albedo.
USTRUCT(BlueprintType)
struct FDeferredToonLightBand
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Light Band", meta=(DisplayName="Starts At", ClampMin="0.0", ToolTip="Inclusive scene-linear reference response lower bound. Bands are sorted at runtime; the first band covers zero."))
    float MinResponse = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Light Band", meta=(DisplayName="Level", ClampMin="0.0", ClampMax="1.0", ToolTip="Discrete light level: 0 darkest, 1 brightest. Also selects the color-curve coordinate and interpolates the two Replace Weights."))
    float Value = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Light Band", meta=(DisplayName="Use Custom Color"))
    bool bOverrideColor = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Light Band", meta=(EditCondition="bOverrideColor", EditConditionHides))
    FLinearColor Color = FLinearColor::White;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Light Band", AdvancedDisplay, meta=(DisplayName="Shadow Texture Influence", ClampMin="0.0", ClampMax="1.0", ToolTip="Influence of the existing 2D/3D shadow textures on this band. Independent of the band's Value."))
    float ShadowMappingWeight = 1.0f;
};

// Optional boundaries extracted from the already styled layers.
UENUM(BlueprintType, meta=(Bitflags, UseEnumValuesAsMaskValuesInEditor="true"))
enum class EDeferredToonOutlineSource : uint8
{
    None = 0 UMETA(Hidden),
    Highlight = 1 UMETA(DisplayName="Direct Highlight"),
    ShadowTexture = 2 UMETA(DisplayName="Shadow Texture"),
    MaterialAO = 4 UMETA(DisplayName="Material AO"),
    RealtimeAO = 8 UMETA(DisplayName="Realtime AO"),
    IndirectDiffuse = 16 UMETA(DisplayName="Indirect Diffuse"),
    Reflection = 32 UMETA(DisplayName="Reflection Bands"),
    BaseColorBoundary = 64 UMETA(DisplayName="Base Color Boundaries"),
};

// [DeferredToon] Stable serialized mode IDs. Mode 1 is a migration token only.
UENUM(BlueprintType)
enum class EDeferredToonVolumeOutputMode : uint8
{
    NativeComposite = 0 UMETA(DisplayName="Scene Color Tint (Advanced)"),
    RecomposeDiffuse = 1 UMETA(Hidden),
    Replace = 2 UMETA(DisplayName="Style Layers Preview"),
    // [DeferredToon] Append to preserve serialized values of existing modes.
    ToonRecompose = 3 UMETA(DisplayName="Toon Recompose"),
    // [DeferredToon] Grade/replace only native visible direct diffuse, optionally retain other lighting.
    DirectLightGrade = 4 UMETA(DisplayName="Direct Light Grade"),
};

// [DeferredToon] Preserve native color grading unless hard two-tone output is selected.
UENUM(BlueprintType)
enum class EDeferredToonIndirectDiffuseStyle : uint8
{
    ColorGrade = 0 UMETA(DisplayName="Color Grade"),
    TwoTone = 1 UMETA(DisplayName="Hard Two-Tone"),
};

// Process the completed environment reflection, not its source lighting or GI.
UENUM(BlueprintType)
enum class EDeferredToonReflectionStyle : uint8
{
    Native = 0 UMETA(DisplayName="Native"),
    HardBands = 1 UMETA(DisplayName="Simplified Hard Bands (Keep Hue)"),
    TwoTone = 2 UMETA(DisplayName="Two-Tone (Original Lit Color)"),
};

USTRUCT(BlueprintType)
struct FDeferredToonSpecularBand
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Specular Band", meta=(DisplayName="Minimum Highlight", ClampMin="0.0", ToolTip="Inclusive scene-linear native specular luminance threshold. Below all thresholds the highlight is zero."))
    float MinHighlight = 0.1f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Specular Band", meta=(DisplayName="Output Level / Blend", ClampMin="0.0", ClampMax="1.0", ToolTip="With a Toon Specular Color node: blend from the shaded surface without direct specular (0) to the material color (1). Without the node: legacy additive brightness multiplier. Band selection stays discrete."))
    float OutputLevel = 1.0f;
    FDeferredToonSpecularBand() = default;
    FDeferredToonSpecularBand(float Minimum, float Level) : MinHighlight(Minimum), OutputLevel(Level) {}
};

// Stable serialized values: append modes to preserve existing assets.
UENUM(BlueprintType)
enum class EDeferredToonDirectSpecularStyle : uint8
{
    Native = 0 UMETA(DisplayName="Native"),
    HardSingleBand = 1 UMETA(DisplayName="Hard Single Band"),
    HardMultiBand = 2 UMETA(DisplayName="Hard Multiple Bands"),
};

// [DeferredToon] Shape and palette are independent; default retains material/light chroma.
UENUM(BlueprintType)
enum class EDeferredToonDirectSpecularColorMode : uint8
{
    NativeChroma = 0 UMETA(DisplayName="Material & Light Color"),
    FixedColor = 1 UMETA(DisplayName="Fixed Color Replacement"),
};

// Serialized values also select the non-Lumen SSAO shader path.
UENUM(BlueprintType)
enum class EDeferredToonScreenSpaceAOMode : uint8
{
    Disabled = 0 UMETA(DisplayName="Disabled (Use Independent AO)"),
    DirectCut = 1 UMETA(DisplayName="Direct Cut"),
    SoftBand = 2 UMETA(DisplayName="Soft Band (3x3)"),
    StableBinary = 3 UMETA(DisplayName="Stable Hard Band"),
    DualScale = 4 UMETA(DisplayName="Dual-Scale Hard Band", ToolTip="Use short depth contacts along creases and broad stable SSAO in deeper recesses."),
};

// [DeferredToon] Artistic material-input AO, separate from native GI and real-time AO.
UENUM(BlueprintType)
enum class EDeferredToonMaterialOcclusionMode : uint8
{
    Disabled = 0 UMETA(DisplayName="Disabled"),
    Grayscale = 1 UMETA(DisplayName="Material Grayscale"),
    HardTwoTone = 2 UMETA(DisplayName="Hard Two-Tone"),
};

// [DeferredToon] Explicit compatibility mode avoids merging unequal saved settings.
UENUM(BlueprintType)
enum class EDeferredToonIndirectOcclusionMode : uint8
{
    Native = 0 UMETA(DisplayName="Native (No Adjustment)"),
    Unified = 1 UMETA(DisplayName="Unified (SkyLight)"),
    Legacy = 2 UMETA(DisplayName="Legacy Sky Settings"),
    HardTwoTone = 3 UMETA(DisplayName="AO Two-Tone (SkyLight)"),
};

// [DeferredToon] Explicit values are permanent serialized/shader IDs, NOT console indices.
// Display numbers and the global CVar use the grouped public indices in DeferredToonDebugViews.h.
// Reordering declarations is safe; never renumber values or rename enumerators for UI changes.
UENUM(BlueprintType)
enum class EDeferredToonDebugView : uint8
{
    // Output / 盒体与输出
    NativeComposite = 0 UMETA(DisplayName="0 - Selected Output"),
    BoxInfluence = 1 UMETA(DisplayName="1 - Box Influence"),
    Priority = 3 UMETA(DisplayName="2 - Priority"),
    ShadowComposite = 2 UMETA(DisplayName="3 - Shadow Composite"),
    // Surface / 表面数据
    BaseColor = 7 UMETA(DisplayName="10 - Base Color"),
    WorldNormal = 8 UMETA(DisplayName="11 - World Normal"),
    Depth = 12 UMETA(DisplayName="12 - Linear Depth"),
    Velocity = 13 UMETA(DisplayName="13 - Velocity"),
    MaterialAO = 47 UMETA(DisplayName="14 - Material AO (Raw)"),
    StyledMaterialAO = 48 UMETA(DisplayName="15 - Material AO (Applied Attenuation)"),
    MaterialAOCoverage = 49 UMETA(DisplayName="16 - Material AO Availability"),
    MaterialClass = 67 UMETA(DisplayName="17 - Material Class"),
    MaterialWeights = 68 UMETA(DisplayName="18 - Lit and Shadow Influence"),
    // Direct diffuse / 直接漫反射
    EffectiveDirectLight = 22 UMETA(DisplayName="20 - Effective Direct Diffuse"),
    EffectiveLightResponse = 23 UMETA(DisplayName="21 - Effective Light Response"),
    LightBandValue = 24 UMETA(DisplayName="22 - Selected Light Band (0 Dark / 1 Light)"),
    DirectLightMask = 14 UMETA(DisplayName="23 - Direct Light Mask"),
    ToonShadowMask = 19 UMETA(DisplayName="24 - Toon Shadow Mask"),
    ToonBinaryShadowMask = 20 UMETA(DisplayName="25 - Toon Binary Shadow Mask"),
    DirectLight = 4 UMETA(DisplayName="26 - Direct Light"),
    DirectLightFacing = 21 UMETA(DisplayName="27 - Direct Light Facing (N dot L)"),
    // Direct specular / 直接高光
    SpecularDirectLight = 18 UMETA(DisplayName="30 - Effective Direct Specular"),
    DirectSpecularMask = 39 UMETA(DisplayName="31 - Direct Specular Hard Mask"),
    StyledDirectSpecular = 40 UMETA(DisplayName="32 - Styled Direct Specular"),
    MaterialSpecularColor = 45 UMETA(DisplayName="33 - Material Highlight Color"),
    MaterialSpecularColorCoverage = 46 UMETA(DisplayName="34 - Material Highlight Color Availability"),
    // Indirect diffuse / 间接漫反射
    IndirectDiffuse = 25 UMETA(DisplayName="40 - Indirect Diffuse"),
    IndirectDiffuseCoverage = 26 UMETA(DisplayName="41 - Indirect Diffuse Availability"),
    IndirectDiffuseBand = 37 UMETA(DisplayName="42 - Indirect Diffuse Two-Tone Mask"),
    // Occlusion / 综合遮蔽
    IndirectOcclusion = 33 UMETA(DisplayName="50 - Indirect Diffuse Occlusion (SkyLight)"),
    IndirectOcclusionBand = 38 UMETA(DisplayName="51 - AO Two-Tone Mask (White = Unoccluded)"),
    IndirectDiffuseBeforeOcclusion = 34 UMETA(DisplayName="52 - Indirect Diffuse Before Occlusion (SkyLight)"),
    IndirectOcclusionCoverage = 35 UMETA(DisplayName="53 - Indirect Occlusion Availability"),
    IndirectOcclusionSource = 36 UMETA(DisplayName="54 - AO Source (Orange=Sky, Black=None)"),
    AmbientOcclusion = 9 UMETA(DisplayName="55 - Screen Space AO"),
    // Sky / 非 Lumen 天光
    SkyDiffuseBeforeAO = 27 UMETA(DisplayName="60 - Sky Diffuse Before AO"),
    SkyOcclusion = 28 UMETA(DisplayName="61 - Sky Combined AO (White = Unoccluded)"),
    SkyOcclusionCoverage = 29 UMETA(DisplayName="62 - Sky AO Split Availability"),
    // Serialization only. Retired views load as selected output. Do not reuse IDs 30-32.
    LumenDiffuseBeforeShortAO = 31 UMETA(Hidden),
    LumenShortRangeAO = 30 UMETA(Hidden),
    LumenShortRangeAOCoverage = 32 UMETA(Hidden),
    // Reflections / 环境镜面反射
    IndirectSpecular = 41 UMETA(DisplayName="80 - Indirect Specular (Environment Reflections)"),
    IndirectSpecularCoverage = 42 UMETA(DisplayName="81 - Indirect Specular Availability"),
    ReflectionReceiver = 50 UMETA(DisplayName="82 - ToonReflection Receiver Tag"),
    StyledIndirectSpecular = 51 UMETA(DisplayName="83 - Styled Environment Reflections"),
    ReflectionBand = 52 UMETA(DisplayName="84 - Reflection Brightness Band"),
    ReflectionHistory = 53 UMETA(DisplayName="85 - Reflection History Acceptance"),
    // Emission / 自发光
    Emissive = 43 UMETA(DisplayName="90 - Material Emissive"),
    EmissiveCoverage = 44 UMETA(DisplayName="91 - Material Emissive Availability"),
    // Shadow inputs / 阴影输入与旧版诊断
    NativeShadow = 5 UMETA(DisplayName="100 - Native Shadow"),
    ShadowChannel = 6 UMETA(DisplayName="101 - Shadow Channel"),
    CombinedShadowMask = 17 UMETA(DisplayName="102 - Combined Shadow Mask"),
    NativeShadowMask = 15 UMETA(Hidden),
    ShadowChannelMask = 16 UMETA(Hidden),
    // Style layers / 实验分层
    StyleMask = 10 UMETA(DisplayName="110 - Style Mask"),
    StyleColor = 11 UMETA(DisplayName="111 - Style Color"),
    // Outline: append stable IDs; public indices occupy the 120 group.
    OutlineMask = 54 UMETA(DisplayName="120 - Outline Mask"),
    OutlineSilhouette = 55 UMETA(DisplayName="121 - Silhouette Outline"),
    OutlineDiffuseBands = 56 UMETA(DisplayName="122 - Diffuse Band Outline"),
    OutlineRegions = 57 UMETA(DisplayName="123 - Outline Region Labels"),
    OutlineOwner = 58 UMETA(DisplayName="124 - Outline Owner and Coverage"),
    OutlineHighlight = 59 UMETA(DisplayName="125 - Direct Highlight Outline"),
    OutlineTexture = 60 UMETA(DisplayName="126 - Shadow Texture Outline"),
    OutlineMaterialAO = 61 UMETA(DisplayName="127 - Material AO Outline"),
    OutlineRealtimeAO = 62 UMETA(DisplayName="128 - Realtime AO Outline"),
    OutlineIndirect = 63 UMETA(DisplayName="129 - Indirect Diffuse Outline"),
    OutlineReflection = 64 UMETA(DisplayName="130 - Reflection Band Outline"),
    OutlineRaw = 65 UMETA(DisplayName="131 - Raw Outline Mask"),
    OutlineHistory = 66 UMETA(DisplayName="132 - Outline History Acceptance"),

    ConsoleGlobal = 255 UMETA(DisplayName="Console / Global"),
};

// [DeferredToon] Authoring UI groups follow output -> bands -> palette -> textures -> bounds.
// Display names, categories and conditions are presentation only; serialized names stay stable.
// Advanced controls remain available without crowding the primary workflow.
// [DeferredToon] Asset-facing component for pre-tonemap multi-box color mapping.
UCLASS(ClassGroup=(Rendering), meta=(BlueprintSpawnableComponent, ToolTip="Styles lighting inside a box. Choose an output, define light bands, then set colors and optional textures. Expand Box & Blending to adjust the affected area."), hidecategories=(Object, Mobility, Activation, Cooking, AssetUserData, ComponentReplication, Tags), MinimalAPI)
class UDeferredToonVolumeComponent : public USceneComponent
{
    GENERATED_UCLASS_BODY()

public:
    // Null retains all previously serialized local settings.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Toon Shared Style", meta=(DisplayName="Shared Shading Profile", ToolTip="Share production shading settings across volumes. Empty uses local settings. Bounds, blending, priority and debug remain local."))
    TObjectPtr<UDeferredToonShadingProfile> SharedShadingProfile = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Toon Shared Style", meta=(DisplayName="Composition", ToolTip="Region: volumes with the same shared profile merge coverage using the maximum weight, without stacking colors. Highest priority wins between styles; ties use stable volume order. Region edge blending fades to the underlying overlay/scene, not another region. Region textures use the shared world frame. Empty profile makes this a separate region style."))
    EDeferredToonVolumeComposition Composition = EDeferredToonVolumeComposition::OrderedOverlay;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Toon Distance LOD", meta=(DisplayName="Distance Tier Mode", EditCondition="Composition == EDeferredToonVolumeComposition::Region", ToolTip="Inherit uses the level profile or console distances. Disabled keeps full near detail. Automatic uses camera-to-surface distances. Fixed applies one tier throughout the box."))
    EDeferredToonDistanceMode DistanceTierMode = EDeferredToonDistanceMode::Inherit;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Toon Distance LOD", meta=(DisplayName="Middle Start Distance", Units="m", ClampMin="0", EditCondition="Composition == EDeferredToonVolumeComposition::Region && DistanceTierMode == EDeferredToonDistanceMode::Automatic", EditConditionHides))
    float MiddleStartMeters = 15.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Toon Distance LOD", meta=(DisplayName="Far Start Distance", Units="m", ClampMin="0", EditCondition="Composition == EDeferredToonVolumeComposition::Region && DistanceTierMode == EDeferredToonDistanceMode::Automatic", EditConditionHides))
    float FarStartMeters = 40.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Toon Distance LOD", meta=(DisplayName="Silhouette Start Distance", Units="m", ClampMin="0", EditCondition="Composition == EDeferredToonVolumeComposition::Region && DistanceTierMode == EDeferredToonDistanceMode::Automatic", EditConditionHides))
    float SilhouetteStartMeters = 80.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Toon Distance LOD", meta=(DisplayName="Fixed Tier", EditCondition="Composition == EDeferredToonVolumeComposition::Region && DistanceTierMode == EDeferredToonDistanceMode::Fixed", EditConditionHides))
    EDeferredToonDistanceTier FixedDistanceTier = EDeferredToonDistanceTier::Near;

    UFUNCTION(BlueprintCallable, Category="Toon Shared Style")
    ENGINE_API void SetComposition(EDeferredToonVolumeComposition NewValue);

    UFUNCTION(BlueprintCallable, Category="Toon Shared Style")
    ENGINE_API void SetSharedShadingProfile(UDeferredToonShadingProfile* Profile);
    UFUNCTION(BlueprintCallable, Category="Toon Shared Style")
    ENGINE_API void MakeShadingLocal();
    ENGINE_API void RefreshSharedShading();

    // [DeferredToon] Fixed GPU capacity; authored intervals do not create shader permutations.
    static constexpr int32 MaxLightBands = 8;

    // Post-lighting outline: all old assets retain the disabled default.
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

    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetAdditionalOutlineSources(int32 Sources);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetStabilizeOutlines(bool bStabilize);


    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Outline", AdvancedDisplay, meta=(DisplayName="Depth Tolerance", ClampMin="0.001", ClampMax="0.2", EditCondition="bEnableOutline", EditConditionHides, ToolTip="Relative inverse-depth discontinuity after continuous slope compensation. Increase to reject small depth differences."))
    float OutlineDepthThreshold = 0.02f;

    UFUNCTION(BlueprintCallable, Category="Toon Outline")
    ENGINE_API void SetOutlineSettings(bool bNewEnabled, FLinearColor NewColor, float NewWidth, float NewOpacity, bool bNewSilhouette, bool bNewDiffuseBands, float NewDepthThreshold);


    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Output", meta=(DisplayName="Enable Toon Volume", DisplayPriority="0"))
    bool bEnabled;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Bounds", meta=(ClampMin="0.0", ClampMax="1.0", UIMin="0.0", UIMax="1.0", DisplayName="Edge Feather", DisplayPriority="1"))
    float EdgeFalloff;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Bounds", meta=(ClampMin="1.0", UIMin="1.0", UIMax="100000.0", DisplayName="Box Half Size", DisplayPriority="0", ToolTip="Local half extents in centimeters. Actor/component scale also affects the final world-space bounds."))
    FVector BoxExtent;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Bounds", AdvancedDisplay, meta=(DisplayName="Edge Feather Curve", DisplayPriority="2", EditCondition="EdgeFalloff > 0.0", EditConditionHides))
    TObjectPtr<UCurveFloat> FalloffCurve;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", AdvancedDisplay, meta=(DisplayName="Shadow Volume Texture (3D)", DisplayPriority="4", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite", EditConditionHides))
    TObjectPtr<UVolumeTexture> ShadowColorVolume;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Textures", AdvancedDisplay, meta=(ClampMin="0.0", ClampMax="1.0", UIMin="0.0", UIMax="1.0", DisplayName="Volume Texture Blend", DisplayPriority="5", EditCondition="ShadowColorVolume != nullptr && ((OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) || OutputMode == EDeferredToonVolumeOutputMode::NativeComposite)", EditConditionHides))
    float ShadowColorVolumeWeight;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Palette", meta=(DisplayName="Light Endpoint Curve", DisplayPriority="1", EditCondition="OutputMode == EDeferredToonVolumeOutputMode::NativeComposite || OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose", EditConditionHides, ToolTip="Toon Recompose: only the color at time 1 is used; empty means white. Without a band palette, intermediate colors blend between the two endpoints. Scene Color Tint samples the full curve."))
    TObjectPtr<UCurveLinearColor> LightingColorCurve;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Palette", meta=(DisplayName="Shadow Endpoint Curve", DisplayPriority="2", ToolTip="Only the color at time 1 is used; empty means black. Without a band palette, intermediate colors blend from this shadow endpoint to the light endpoint."))
    TObjectPtr<UCurveLinearColor> ShadowColorCurve;

    // [DeferredToon] Serialized compatibility fields only. No render-thread binding.
    UPROPERTY(BlueprintReadWrite, Category="Deferred Toon Volume|Deprecated", meta=(DeprecatedProperty, DeprecationMessage="Angular selection retired; use EffectiveLightThreshold."))
    float DirectLightMaskThreshold;
    UPROPERTY(BlueprintReadWrite, Category="Deferred Toon Volume|Deprecated", meta=(DeprecatedProperty, DeprecationMessage="Strict binary selection has no softness."))
    float DirectLightMaskSoftness;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Output", meta=(ClampMin="0.0", ClampMax="1.0", UIMin="0.0", UIMax="1.0", DisplayName="Effect Strength", DisplayPriority="2", ToolTip="Overall blend with the scene. 0 bypasses this volume; 1 applies its full effect inside the box."))
    float BlendWeight;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Output", meta=(DisplayName="Output Mode", DisplayPriority="1", ToolTip="Direct Light Grade processes native direct diffuse. Toon Recompose outputs the palette with optional material color. Scene Color Tint and Style Layers Preview are auxiliary modes."))
    EDeferredToonVolumeOutputMode OutputMode;

    // [DeferredToon] Independent two-band output controls; colors come from
    // LightingColorCurve/ShadowColorCurve at time 1.0 in linear space.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Palette", meta=(ClampMin="0.0", ClampMax="1.0", ToolTip="0 uses pure authored replacement colors; 1 multiplies replacement colors/textures by material Base Color.", DisplayName="Material Color Influence", DisplayPriority="5", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose || OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade)", EditConditionHides))
    float BaseColorWeight;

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
    float ToonShadowThreshold;

    // [DeferredToon] Selection is independent of material-colored RGB; color mapping follows selection.
    UPROPERTY(BlueprintReadWrite, Category="Deferred Toon Volume|Deprecated", meta=(DeprecatedProperty, DeprecationMessage="Effective lighting is now the only production selector."))
    bool bUseEffectiveLighting = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Bands", meta=(ClampMin="0.0", UIMax="10.0", ToolTip="Two-band compatibility threshold. With Light Bands enabled, use their Min Response values instead. Debug 23/24/25 retain this binary reference.", DisplayName="Two-Band Threshold", DisplayPriority="1"))
    float EffectiveLightThreshold = 0.1f;

    // [DeferredToon] Opt in so existing serialized volumes retain their two-band behavior.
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

    // [DeferredToon] Opt-in preserves old assets and exposes reflections independently.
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

    // [DeferredToon] Native is opt-out: existing assets retain the original residual.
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

    // [DeferredToon] Opt-in split preserves legacy residual weights in existing assets.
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


    // [DeferredToon] One authoring interface, selected by actual per-pixel provider validity.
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

    // [DeferredToon] Threshold native visibility, never indirect RGB luminance.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Occlusion", meta=(DisplayName="AO Two-Tone Threshold", DisplayPriority="2", ClampMin="0.0", ClampMax="1.0", EditCondition="IndirectOcclusionMode == EDeferredToonIndirectOcclusionMode::HardTwoTone && OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade", EditConditionHides, ToolTip="Native AO visibility below this threshold selects occlusion; equality is unoccluded. Higher values grow the occluded region. Restores captured indirect diffuse before AO, grades it, then applies a two-level scalar attenuation to combined direct and indirect diffuse. Does not quantize GI brightness or color. Use view 51 to inspect the binary mask."))
    float IndirectOcclusionThreshold = 0.8f;


    // [DeferredToon] Optional sky-only occlusion grading, separate from diffuse color.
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

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Debug", meta=(DisplayName="Buffer Preview", DisplayPriority="0", ToolTip="Local buffer preview. Console / Global follows the debug remote or CVar; Selected Output shows the current output mode. 22 displays the selected band."))
    EDeferredToonDebugView DebugView;

    // [DeferredToon] This is the editor-facing switch for the authoring UI.
    // StyleProfile remains the reusable asset path; InlineLayers is intended
    // for fast iteration directly on the placed volume.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Style Lab", meta=(DisplayName="Layer Source", DisplayPriority="0", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::Replace || DebugView == EDeferredToonDebugView::StyleMask || DebugView == EDeferredToonDebugView::StyleColor || DebugView == EDeferredToonDebugView::ConsoleGlobal)", EditConditionHides))
    EDeferredToonStyleSource StyleSource;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Style Lab", meta=(EditConditionHides, DisplayName="Layer Profile", DisplayPriority="1", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::Replace || DebugView == EDeferredToonDebugView::StyleMask || DebugView == EDeferredToonDebugView::StyleColor || DebugView == EDeferredToonDebugView::ConsoleGlobal) && StyleSource == EDeferredToonStyleSource::StyleProfile"))
    TObjectPtr<UDeferredToonStyleProfile> StyleProfile;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Style Lab", meta=(EditConditionHides, TitleProperty="InputId", DisplayName="Input Layers", DisplayPriority="2", EditCondition="(OutputMode == EDeferredToonVolumeOutputMode::Replace || DebugView == EDeferredToonDebugView::StyleMask || DebugView == EDeferredToonDebugView::StyleColor || DebugView == EDeferredToonDebugView::ConsoleGlobal) && StyleSource == EDeferredToonStyleSource::InlineLayers"))
    TArray<FDeferredToonStyleInputLayer> StyleLayers;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon Bounds", AdvancedDisplay, meta=(ClampMin="-2147483648", ClampMax="2147483647", DisplayName="Overlap Priority", DisplayPriority="3", ToolTip="Controls processing order when volumes overlap. Higher values are collected and processed first; subsequent volumes can blend over them."))
    int32 Priority;

    /** Stable authoring ID used as the final deterministic sort key. */
    UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Toon Advanced", meta=(ClampMin="0", DisplayName="Stable Sort ID", DisplayPriority="1", ToolTip="Automatic stable identifier used to break equal-priority ties. Not a shading control."))
    int32 ObjectID;

    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetEnabled(bool bNewEnabled);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetEdgeFalloff(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetBoxExtent(FVector NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetFalloffCurve(UCurveFloat* NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowColorVolume(UVolumeTexture* NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowColorVolumeWeight(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetLightingColorCurve(UCurveLinearColor* NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowColorCurve(UCurveLinearColor* NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume", meta=(DeprecatedFunction, DeprecationMessage="Retired compatibility entry; use Effective Light Threshold. This call has no rendering effect.")) ENGINE_API void SetDirectLightMaskThreshold(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume", meta=(DeprecatedFunction, DeprecationMessage="Retired compatibility entry; use Effective Light Threshold. This call has no rendering effect.")) ENGINE_API void SetDirectLightMaskSoftness(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetBlendWeight(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetOutputMode(EDeferredToonVolumeOutputMode NewValue);
    // [DeferredToon] Runtime controls invalidate the render-thread snapshot.
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetBaseColorWeight(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetBaseColorWeights(bool bSeparate, float LitWeight, float ShadowWeight);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetMaterialResponses(const TArray<FDeferredToonMaterialResponse>& Responses, bool bInferClasses);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetToonShadowThreshold(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetDebugView(EDeferredToonDebugView NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetStyleSource(EDeferredToonStyleSource NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetStyleProfile(UDeferredToonStyleProfile* NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetPriority(int32 NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetObjectID(int32 NewValue);

    // [DeferredToon] Runtime setters refresh the immutable render proxy.
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume", meta=(DeprecatedFunction, DeprecationMessage="Retired compatibility entry; use Effective Light Threshold. This call has no rendering effect.")) ENGINE_API void SetUseEffectiveLighting(bool NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetEffectiveLightThreshold(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetLitColorReplaceWeight(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowColorReplaceWeight(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetOtherLightingWeight(float NewValue);
    // [DeferredToon] Runtime setters invalidate the render-thread snapshot.
    // [DeferredToon] Runtime changes refresh the immutable render-thread snapshot.
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetDirectSpecularStyle(EDeferredToonDirectSpecularStyle NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetDirectSpecularBands(const TArray<FDeferredToonSpecularBand>& NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetDirectSpecularThreshold(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetDirectSpecularColorMode(EDeferredToonDirectSpecularColorMode NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetDirectSpecularColor(FLinearColor NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetDirectSpecularIntensity(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetOverrideEmissive(bool NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetEmissiveIntensity(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetOverrideIndirectSpecular(bool NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectSpecularIntensity(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetReflectionStyle(EDeferredToonReflectionStyle NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetStabilizeReflections(bool NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetReflectionDetailRadius(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetReflectionBandCount(int32 NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetReflectionBandRange(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetReflectionTwoToneThreshold(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetReflectionDarkColor(FLinearColor NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetOnlyTaggedReflections(bool NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetOverrideIndirectDiffuse(bool NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectDiffuseIntensity(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectDiffuseStyle(EDeferredToonIndirectDiffuseStyle NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectDiffuseThreshold(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectDiffuseDarkColor(FLinearColor NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectDiffuseColor(FLinearColor NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectDiffuseColorReplaceWeight(float NewValue);
    // [DeferredToon] Runtime authoring invalidates the scene proxy.
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetScreenSpaceAOMode(EDeferredToonScreenSpaceAOMode NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetScreenSpaceAOThreshold(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetScreenSpaceAOStrength(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetScreenSpaceAOColorWeight(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetScreenSpaceAODeepColor(FLinearColor NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetOutlineRealtimeAOStrength(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectOcclusionMode(EDeferredToonIndirectOcclusionMode NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetMaterialOcclusionMode(EDeferredToonMaterialOcclusionMode NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetMaterialOcclusionStrength(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetMaterialOcclusionThreshold(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectOcclusionStrength(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetIndirectOcclusionThreshold(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetOverrideSkyOcclusion(bool NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetSkyOcclusionStrength(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetSkyOcclusionColor(FLinearColor NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetSkyOcclusionColorReplaceWeight(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowTexture(UTexture2D* NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowTextureWeight(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowTextureTiling(FVector2D NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowTextureOffset(FVector2D NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowTextureVariation(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowTextureSecondaryScale(float NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume") ENGINE_API void SetShadowTextureSecondaryRotation(float NewValue);

    // [DeferredToon] Editor presets and runtime APIs share the same proxy invalidation.
    UFUNCTION(BlueprintCallable, CallInEditor, Category="Toon Bands", meta=(DisplayName="Reset to Four Bands", ToolTip="Replaces the current band array with the four-band preset and enables it. Existing colors and other output controls are retained. Undo is supported."))
    ENGINE_API void ApplyFourLightBands();
    UFUNCTION(BlueprintCallable, CallInEditor, Category="Toon Bands", meta=(DisplayName="Use Two Bands", ToolTip="Disables multiple bands without deleting your saved band array. Undo is supported."))
    ENGINE_API void UseTwoBandCompatibility();
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume|Light Bands") ENGINE_API void SetUseLightBands(bool NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume|Light Bands") ENGINE_API void SetLightBands(const TArray<FDeferredToonLightBand>& NewValue);
    UFUNCTION(BlueprintCallable, Category="Deferred Toon Volume|Light Bands") ENGINE_API void SetLightBandColorCurve(UCurveLinearColor* NewValue);

    UFUNCTION(BlueprintPure, Category="Deferred Toon Volume") int32 GetObjectID() const { return ObjectID; }
    ENGINE_API FDeferredToonVolumeSceneProxy* CreateSceneProxy();

#if WITH_EDITOR
    virtual void PostEditUndo() override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
    virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif

protected:
    // [DeferredToon] Migrate retired serialized output without reusing its enum value.
    // [DeferredToon] Version old assets without changing their saved appearance.
    virtual void Serialize(FArchive& Ar) override;
    virtual void PostLoad() override;
    virtual void OnRegister() override;
    virtual void OnUnregister() override;
    virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
    virtual void SendRenderTransform_Concurrent() override;
    virtual void DestroyRenderState_Concurrent() override;

    void BindCurveDelegates();
    void UnbindCurveDelegates();
    void OnReferencedCurveChanged(UCurveBase* Curve, EPropertyChangeType::Type ChangeType);
#if WITH_EDITORONLY_DATA
    FDelegateHandle FalloffCurveChangedHandle;
    FDelegateHandle LightingColorCurveChangedHandle;
    FDelegateHandle ShadowColorCurveChangedHandle;
    FDelegateHandle LightBandColorCurveChangedHandle; // [DeferredToon]
    TWeakObjectPtr<UCurveBase> BoundFalloffCurve;
    TWeakObjectPtr<UCurveBase> BoundLightingColorCurve;
    TWeakObjectPtr<UCurveBase> BoundShadowColorCurve;
    TMap<TWeakObjectPtr<UCurveBase>, FDelegateHandle> BoundClassCurves;
    TWeakObjectPtr<UCurveBase> BoundLightBandColorCurve; // [DeferredToon]
#endif

private:
#if WITH_EDITOR
    void HandlePostEditChange(FName PropertyName);
#endif
    void BindSharedShading();
    void UnbindSharedShading();
    TWeakObjectPtr<UDeferredToonShadingProfile> BoundShadingProfile;
    FDelegateHandle ShadingChangedHandle;
    void SendRenderTransformCommand();
    FDeferredToonVolumeSceneProxy* DeferredToonVolumeSceneProxy;
};


