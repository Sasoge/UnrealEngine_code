#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"
#include "Engine/DeferredToonInputRegistry.h"
#include "Math/Color.h"

class UDeferredToonVolumeComponent;

// [DeferredToon] Render-thread POD snapshot; no UObject references are retained.
/** Render-thread-owned immutable data for a deferred toon color volume. */
class FDeferredToonVolumeSceneProxy
{
public:
    static constexpr int32 CurveSampleCount = 16;
    ENGINE_API explicit FDeferredToonVolumeSceneProxy(const UDeferredToonVolumeComponent* Component);
    ENGINE_API ~FDeferredToonVolumeSceneProxy();

    void UpdateComponentTransform(const FTransform& Transform);

    const FTransform& GetWorldTransform() const { return WorldTransform; }
    const FTransform& GetInverseTransform() const { return InverseTransform; }
    const FBox& GetWorldBounds() const { return WorldBounds; }
    bool IsEnabled() const { return bEnabled; }
    int32 GetPriority() const { return Priority; }
    int32 GetObjectID() const { return ObjectID; }
    uint32 GetStableSortKey() const { return StableSortKey; }
    const FString& GetStableSortPath() const { return StableSortPath; }

    FTransform WorldTransform;
    FTransform InverseTransform;
    FBox WorldBounds;
    bool bRegionComposition = false;
    // XYZ are ordered camera-to-surface thresholds in cm. W encodes the box policy.
    static constexpr float InheritDistanceTier = -1.f;
    static constexpr float AutomaticDistanceTier = -2.f;
    FVector4f RegionDistanceSettings = FVector4f(0, 0, 0, InheritDistanceTier);
    FObjectKey ShadingGroupKey;
    FMatrix44f WorldToRegionTexture = FMatrix44f::Identity;
    FVector LocalBoxExtent = FVector(1.0f);
    bool bEnabled = true;
    float EdgeFalloff = 0.25f;
    float ShadowColorVolumeWeight = 0.0f;
    float BlendWeight = 1.0f;
    // [DeferredToon] Snapshot the enum as POD so the render thread never
    // retains a UObject/component reference.
    uint8 OutputMode = 0;
    // [DeferredToon] Exact curve endpoints and independent reconstruction POD.
    float BaseColorWeight = 0.0f;
    static constexpr int32 MaterialClassCount = 7;
    // XY = lit/shadow influence. Default ZW flag split/class use and automatic inference.
    FVector4f MaterialWeights[MaterialClassCount];
    FVector4f MaterialTints[MaterialClassCount];
    float ToonShadowThreshold = 0.5f;
    FLinearColor ToonLitColor = FLinearColor::White;
    FLinearColor ToonDarkColor = FLinearColor::Black;
    // [DeferredToon] 255 follows the global console; other values are stable shader IDs.
    uint8 DebugView = 255;
    FObjectKey DebugPreviewKey; // Identity only: never resolved on the render thread.
    // [DeferredToon] Effective selection and color mapping POD/resources.
    float EffectiveLightThreshold = 0.1f;
    // [DeferredToon] Packed, sorted intervals: minimum, value, texture influence, replace weight.
    static constexpr int32 MaxLightBands = 8;
    uint32 LightBandCount = 0;
    TStaticArray<FVector4f, MaxLightBands> LightBandParams;
    static constexpr int32 PaletteSize = MaterialClassCount * MaxLightBands;
    // Class-major RGB and its equivalent outline region in W. Row 0 is the global palette.
    TStaticArray<FVector4f, PaletteSize> LightBandColors;
    float LitColorReplaceWeight = 0.0f;
    float ShadowColorReplaceWeight = 1.0f;
    float OtherLightingWeight = 1.0f;
    // [DeferredToon] Independent direct-specular band; no new render target.
    bool bEnableOutline = false;
    bool bOutlineSilhouette = true;
    bool bOutlineDiffuseBands = true;
    uint32 AdditionalOutlineSources = 0;
    bool bStabilizeOutlines = true;
    float OutlineTextureContrast = 0.15f;

    float OutlineBaseColorWidth = 0.5f;

    float OutlineBaseColorContrast = 0.2f;

    float OutlineBaseColorInkStrength = 1.0f;
    FLinearColor OutlineColor = FLinearColor(0.015f, 0.01f, 0.008f, 1.0f);
    float OutlineWidth = 2.0f;
    float OutlineOpacity = 1.0f;
    float OutlineDepthThreshold = 0.02f;
    uint8 DirectSpecularStyle = 0;
    float DirectSpecularThreshold = 0.1f;
    static constexpr int32 MaxSpecularBands = 8;
    uint32 SpecularBandCount = 0;
    TStaticArray<FVector4f, MaxSpecularBands> SpecularBandParams;
    uint8 DirectSpecularColorMode = 0;
    FLinearColor DirectSpecularColor = FLinearColor::White;
    float DirectSpecularIntensity = 1.0f;
    // [DeferredToon] Optional independent indirect diffuse grade.
    bool bOverrideEmissive = false;
    float EmissiveIntensity = 1.0f;
    bool bOverrideIndirectSpecular = false;
    bool bOnlyTaggedReflections = false;
    float IndirectSpecularIntensity = 1.0f;
    uint8 ReflectionStyle = 0;
    bool bStabilizeReflections = true;
    float ReflectionDetailRadius = 2.0f;
    uint32 ReflectionBandCount = 4;
    float ReflectionBandRange = 1.0f;
    FLinearColor ReflectionDarkColor = FLinearColor(0.015f, 0.025f, 0.04f, 1.0f);
    bool bOverrideIndirectDiffuse = false;
    uint8 IndirectDiffuseStyle = 0;
    float IndirectDiffuseThreshold = 0.1f;
    FLinearColor IndirectDiffuseDarkColor = FLinearColor::Black;
    float IndirectDiffuseIntensity = 1.0f;
    FLinearColor IndirectDiffuseColor = FLinearColor::White;
    float IndirectDiffuseColorReplaceWeight = 0.0f;
    // Mode, visibility threshold and diffuse attenuation. Zero mode uses the existing AO policy.
    FVector3f ScreenSpaceAO = FVector3f::ZeroVector;
    // [DeferredToon] Optional sky split controls.
    bool bOverrideSkyOcclusion = false;
    float SkyOcclusionStrength = 1.0f;
    FLinearColor SkyOcclusionColor = FLinearColor::Black;
    float SkyOcclusionColorReplaceWeight = 0.0f;
    // [DeferredToon] Lumen short-range diffuse AO, independent from sky AO.
    bool bHardIndirectOcclusion = false;
    uint8 MaterialOcclusionMode = 0;
    float MaterialOcclusionStrength = 1.0f;
    float MaterialOcclusionThreshold = 0.5f;
    float IndirectOcclusionThreshold = 0.8f;
    bool bUnifiedIndirectOcclusion = false; // [DeferredToon] Can operate without indirect color grading.
    bool bOverrideLumenShortRangeAO = false;
    float LumenShortRangeAOStrength = 1.0f;
    float ShadowTextureWeight = 1.0f;
    FVector2D ShadowTextureTiling = FVector2D(1.0, 1.0);
    FVector2D ShadowTextureOffset = FVector2D::ZeroVector;
    // Scaled rotation (cos, sin), variation strength, reserved.
    FVector4f ShadowTextureVariationParams = FVector4f(1.0f, 0.0f, 0.0f, 0.0f);
    ENGINE_API FRHITexture* GetShadowTextureRHI() const;

    // [DeferredToon] Only fixed POD data crosses to the renderer; the asset
    // pointer itself remains owned by the component/editor side.
    bool bUseStyleProfile = false;
    bool bUseInlineStyleLayers = false;
    FDeferredToonInputStack InputStack;
    int32 Priority = 0;
    int32 ObjectID = 0;
    uint32 StableSortKey = 1;
    FString StableSortPath;
    TStaticArray<float, CurveSampleCount> FalloffSamples;
    TStaticArray<FLinearColor, CurveSampleCount> LightingColorSamples;
    ENGINE_API FRHITexture* GetShadowColorVolumeRHI() const;

private:
    FTextureReferenceRHIRef ShadowTextureReference;
    FTextureReferenceRHIRef ShadowColorVolumeReference;
};

struct FDeferredToonVolumeView
{
    const FDeferredToonVolumeSceneProxy* Proxy = nullptr;
};

using FDeferredToonVolumeViewArray = TArray<FDeferredToonVolumeView>;

ENGINE_API FDeferredToonVolumeSceneProxy* CreateDeferredToonVolumeSceneProxy(const UDeferredToonVolumeComponent* Component);
ENGINE_API void AddDeferredToonVolumeProxy(class FSceneInterface* Scene, FDeferredToonVolumeSceneProxy* Proxy);
ENGINE_API void RemoveDeferredToonVolumeProxy(class FSceneInterface* Scene, FDeferredToonVolumeSceneProxy* Proxy);
ENGINE_API void UpdateDeferredToonVolumeProxyTransform(FDeferredToonVolumeSceneProxy* Proxy, const FTransform& Transform);
ENGINE_API void DestroyDeferredToonVolumeSceneProxy(FDeferredToonVolumeSceneProxy* Proxy);
