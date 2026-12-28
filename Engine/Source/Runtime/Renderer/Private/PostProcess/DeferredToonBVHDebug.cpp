#include "PostProcess/DeferredToonBVHDebug.h"

#if WITH_EDITOR
#include "DeferredToonBVH.h"
#include "PostProcess/DeferredToonRegions.h"
#include "PostProcess/DeferredToonOutline.h"
#include "PostProcess/PostProcessDeferredToonVolumes.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "DistanceFieldLightingShared.h"
#include "GlobalShader.h"
#include "GlobalDistanceFieldParameters.h"
#include "GlobalRenderResources.h"
#include "LightRendering.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "ScenePrivate.h"
#include "SceneTextureParameters.h"
#include "TextureResource.h"
#include "UnrealEngine.h"
#include "VirtualShadowMaps/VirtualShadowMapArray.h"
#include "VirtualShadowMaps/ToonStructureLighting.h"

extern int32 GDistanceFieldOffsetDataStructure;
extern int32 GDFShadowCompactCulledObjects;
extern int32 GShadowScatterTileCulling;
extern float GShadowCullTileWorldSize;
extern float GDFShadowTwoSidedMeshDistanceBiasScale;

namespace ToonBVHDebug
{
static TAutoConsoleVariable<int32> Mode(
    TEXT("r.Toon.BVH"), 0,
    TEXT("Editor snapshot: run Toon.BVH.Build first. 0 off, 1 receiver mask, 2 instance / slot, 3 distance, 4 offscreen, 5 normals, 6 bands."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> SDFMode(
    TEXT("r.Toon.SDF"), 0,
    TEXT("Editor global distance field probe. -1 maintain, 0 off, 1 mask, 2 clipmaps, 3 distance, 4 offscreen, 5 normals, 6 bands. ")
    TEXT("Toon.SDF.Capture: 7 base color, 8 tinted bands, 9 validity. Toon.SDF.Build: 12 candidates, 13 local slot, 14 UV color, 15 vertex-normal bands, ")
    TEXT("16 validity, 17 world vertex normals, 19 retry (cyan recovered, yellow unresolved), 21 hit roughness, 22 hit metallic, ")
    TEXT("24 hit diffuse (unshadowed), 26 hit diffuse with main-light VSM, 27 VSM coverage (green lit, blue blocked, ")
    TEXT("red unavailable, black back-facing, gray no surface). 30/31 hit diffuse with Global/Mesh SDF sun shadows, ")
    TEXT("32/33 corresponding visibility (same colors as 27). Positive modes override r.Toon.BVH."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> CacheShadowTiles(
    TEXT("r.Toon.SDF.CacheShadowTiles"), 1,
    TEXT("Reuse Mesh SDF sun caster lists while light, object data and culling bounds are unchanged. 0 rebuilds each frame."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> SDFStructure(
    TEXT("r.Toon.SDF.Structure"), 2,
    TEXT("SM6 mirror hit shading for registered bars: 0 off, 1 representative faces, 2 faces and thin-bar coverage, ")
    TEXT("3 diagnostics (red faces, green coverage correction, blue registered hit), ")
    TEXT("4 reflected cone coverage, 5 cone diagnostics (red direct, green gap fill, blue missing layer)."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> SDFOutline(
    TEXT("r.Toon.SDF.Outline"), 1,
    TEXT("Reflected contours in shaded Toon mirrors: 0 off, 1 on, 2 preview contours on the receiver."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<float> SDFOutlineStrength(
    TEXT("r.Toon.SDF.OutlineStrength"), 0.75f,
    TEXT("Coverage of reflected contours in the combined outline (0-1)."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> SDFFarBuildings(
    TEXT("r.Toon.SDF.FarBuildings"), 1,
    TEXT("Mirror building detail by reflected path length: 0 off, 1 automatic, 2 show facade (blue) and grouped openings (green)."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> SDFHoleFill(
    TEXT("r.Toon.SDF.HoleFill"), 1,
    TEXT("Local mirror gap reconstruction after adaptive mesh retries: 0 off, 1 repair isolated misses, ")
    TEXT("2 show repaired pixels in green. Diffuse readback keeps the original trace status."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> SDFRetry(
    TEXT("r.Toon.SDF.Retry"), 2,
    TEXT("Local mesh miss recovery for Toon mirrors: 0 off, 1 single candidate batch, 2 adaptive batches (default)."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> ColorDump(TEXT("r.Toon.SDF.ColorDump"), 0,
    TEXT("New positive id reads back linear RGB and validity in modes 7-9 or 12-16, signed world normals and validity in mode 17, ")
    TEXT("coarse cm, local cm, retry steps and validity in mode 19, roughness, metallic, class ID and validity in modes 21-22, ")
    TEXT("scene-linear diffuse and validity in 24/26/30/31, or facing, query validity, visibility and hit status in 27/32/33, to Saved/ToonSDF."), ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> SDFDump(
    TEXT("r.Toon.SDF.Dump"), 0,
    TEXT("New positive id reads back distance, step index sum, offscreen flag, clipmap+1 in Saved/ToonSDF. Set r.Toon.BVH.Dump in the same frame for a paired capture."),
    ECVF_RenderThreadSafe);
static int32 LastSDFDump = 0;
static int32 LastColorDump = 0;
static TAutoConsoleVariable<int32> Dump(
    TEXT("r.Toon.BVH.Dump"), 0,
    TEXT("Change to a positive integer for one raw hit readback in Saved/ToonBVH. Exclude this frame from timings."),
    ECVF_RenderThreadSafe);

// Only the light-space index is persistent. The object buffer, atlas and
// translated-world transform must still be bound from the current view.
struct FMeshShadowTiles
{
    TRefCountPtr<FRDGPooledBuffer> Counts, Offsets, Indices;
    FIntPoint GridSize = FIntPoint::ZeroValue;
    FMatrix WorldToShadow = FMatrix::Identity;
    FVector ViewOrigin = FVector::ZeroVector;
    double SafeMove = -1;
    float TileSize = 0;
    float ViewDistanceScale = 0;
    int32 NumObjects = 0;
    bool bShortIndices = false;

    // CullObjectsForShadowCS tests min/max draw distance even for a directional
    // light. By the triangle inequality, a move shorter than the nearest cutoff
    // cannot change membership. Only scan once on the first move after a build.
    bool AllowsCamera(const FScene& Scene, FVector Eye)
    {
        const double Moved = FVector::Distance(Eye, ViewOrigin);
        if (Moved == 0) return true;
        if (SafeMove < 0)
        {
            SafeMove = TNumericLimits<double>::Max();
            for (const FPrimitiveAndInstance& Object : Scene.DistanceFieldSceneData.PrimitiveInstanceMapping)
            {
                const int32 Index = Object.Primitive->GetIndex();
                if (!Scene.PrimitiveBounds.IsValidIndex(Index)) { SafeMove = 0; break; }
                const FPrimitiveBounds& Bounds = Scene.PrimitiveBounds[Index];
                const float Min = FMath::Abs(Bounds.MinDrawDistance);
                const float Max = FMath::Max(0.f, Bounds.MaxCullDistance) * ViewDistanceScale;
                if (Min <= 0 && Max <= 0) continue;
                const FVector Center = Object.Origin + FVector(Object.WorldBoundsRelativeToOrigin.GetCenter());
                const double Distance = FVector::Distance(ViewOrigin, Center);
                // Leave slack for the float comparisons in the translated GPU cull.
                const double Slack = 1.0 + 1.e-5 * Distance;
                if (Min > 0) SafeMove = FMath::Min(SafeMove, FMath::Abs(Distance - Min) - Slack);
                if (Max > 0) SafeMove = FMath::Min(SafeMove, FMath::Abs(Distance - Max) - Slack);
                if (SafeMove <= Moved) return false;
            }
        }
        return Moved < SafeMove;
    }

    void Bind(FRDGBuilder& GraphBuilder, FLightTileIntersectionParameters& Out) const
    {
        Out.ShadowTileListGroupSize = GridSize;
        Out.ShadowMaxObjectsPerTile = GAverageObjectsPerShadowCullTile;
        Out.ShadowTileNumCulledObjects = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Counts), PF_R32_UINT);
        Out.ShadowTileStartOffsets = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Offsets), PF_R32_UINT);
        Out.ShadowTileArrayData = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Indices), bShortIndices ? PF_R16_UINT : PF_R32_UINT);
    }
};

class FStorage : public FRenderResource
{
public:
    FSceneInterface* Owner = nullptr;
    TUniquePtr<FToonBVHSnapshot> Pending;
    FMeshShadowTiles ShadowTiles;
    TRefCountPtr<FRDGPooledBuffer> Nodes, Triangles, Instances;
    TRefCountPtr<FRDGPooledBuffer> Attributes, Bindings, Colors;
    FVector Anchor = FVector::ZeroVector;
    uint32 Root = 0;
    int32 LastDump = 0;
    void Clear()
    {
        Owner = nullptr;
        Pending.Reset();
        ShadowTiles = {};
        Nodes.SafeRelease();
        Triangles.SafeRelease();
        Instances.SafeRelease();
        Attributes.SafeRelease();
        Bindings.SafeRelease();
        Colors.SafeRelease();
        LastDump = 0;
    }
    virtual void ReleaseRHI() override { Clear(); }
};
static TGlobalResource<FStorage> Storage;
static TGlobalResource<FStorage> SharedMeshes;
static bool ShowsMaterialProperties(int32 ModeValue) { return ModeValue == 21 || ModeValue == 22; }
static bool WantsHitVSM(int32 ModeValue) { return ModeValue == 26 || ModeValue == 27; }
static bool WantsGlobalShadow(int32 ModeValue) { return ModeValue == 30 || ModeValue == 32; }
static bool WantsMeshShadow(int32 ModeValue) { return ModeValue == 31 || ModeValue == 33; }
static bool ShowsVisibility(int32 ModeValue) { return ModeValue == 27 || ModeValue == 32 || ModeValue == 33; }
static bool ShadesHits(int32 ModeValue)
{
    return ModeValue == 24 || WantsHitVSM(ModeValue) || WantsGlobalShadow(ModeValue) || WantsMeshShadow(ModeValue);
}
static bool UsesMeshCache(int32 ModeValue)
{
    return (ModeValue >= 12 && ModeValue <= 17) || ModeValue == 19 || ShowsMaterialProperties(ModeValue)
        || ShadesHits(ModeValue);
}

class FSurface : public FRenderResource
{
public:
    FSceneInterface* Owner = nullptr;
    FVector Origin = FVector::ZeroVector;
    FBox Bounds{ForceInit};
    FTextureRHIRef Color, Depth;
    void Clear()
    {
        Owner = nullptr;
        Color.SafeRelease();
        Depth.SafeRelease();
    }
    virtual void ReleaseRHI() override { Clear(); }
};
static TGlobalResource<FSurface> Surface;

// Primary-view receiver tier, shared by the trace and final ink resolve.
BEGIN_SHADER_PARAMETER_STRUCT(FMirrorReceiverParameters,)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D, MirrorRegionSelection)
    SHADER_PARAMETER(uint32, UseMirrorReceiverLOD)
END_SHADER_PARAMETER_STRUCT()

class FTraceCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FTraceCS)
    SHADER_USE_PARAMETER_STRUCT(FTraceCS, FGlobalShader)
    class FUseGlobalSDF : SHADER_PERMUTATION_BOOL("TOON_USE_GLOBAL_SDF");
    class FUseSurface : SHADER_PERMUTATION_BOOL("TOON_USE_SURFACE_CACHE");
    class FUseMesh : SHADER_PERMUTATION_BOOL("TOON_USE_MESH_CACHE");
    class FRetry : SHADER_PERMUTATION_INT("TOON_SDF_RETRY", 3);
    class FShadeHits : SHADER_PERMUTATION_BOOL("TOON_SHADE_HITS");
    class FHitVSM : SHADER_PERMUTATION_BOOL("TOON_HIT_VSM");
    class FHitSDF : SHADER_PERMUTATION_INT("TOON_HIT_SDF", 3); // 0 off, 1 global, 2 mesh
    class FAtlasLayout : SHADER_PERMUTATION_INT("OFFSET_DATA_STRUCT", 3);
    class FCompactTiles : SHADER_PERMUTATION_BOOL("COMPACT_CULLED_SHADOW_OBJECTS");
    class FHitStructure : SHADER_PERMUTATION_INT("TOON_HIT_STRUCTURE", 3); // Off, neighbor resolve, ray cone
    using FPermutationDomain = TShaderPermutationDomain<FUseGlobalSDF, FUseSurface, FUseMesh, FRetry, FShadeHits, FHitVSM,
        FHitSDF, FAtlasLayout, FCompactTiles, FHitStructure>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, GlobalDistanceFieldPageObjectGridBuffer)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, SurfaceBindings)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, SurfaceAttributes)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>, SurfaceColors)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FToonHitBox>, HitBoxes)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FToonHitStyle>, HitStyles)
        SHADER_PARAMETER_STRUCT_INCLUDE(FMirrorReceiverParameters, ReceiverLOD)
        SHADER_PARAMETER_STRUCT_INCLUDE(FToonVSMReceiverParameters, MirrorRows)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>, HitSections)
        SHADER_PARAMETER(FVector2f, HitStructureWidths)
        SHADER_PARAMETER(uint32, HitStructureMode)
        SHADER_PARAMETER(uint32, HitHoleFill)
        SHADER_PARAMETER(uint32, HitInk)
        SHADER_PARAMETER(uint32, HitFarMode)
        SHADER_PARAMETER(float, HitTierTransition)
        SHADER_PARAMETER(float, HitWindowPixels)
        SHADER_PARAMETER(uint32, HitWindowHeader)
        SHADER_PARAMETER(FVector3f, HitWindowOrigin)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, HitWindows)
        SHADER_PARAMETER(uint32, HitBoxCount)
        SHADER_PARAMETER(FVector3f, HitLightDirection)
        SHADER_PARAMETER(FVector3f, HitLightColor)
        SHADER_PARAMETER(int32, HitSunVSM)
        SHADER_PARAMETER_STRUCT_INCLUDE(FVirtualShadowMapSamplingParameters, HitShadowMaps)
        SHADER_PARAMETER_STRUCT_INCLUDE(FDistanceFieldObjectBufferParameters, ShadowObjects)
        SHADER_PARAMETER_STRUCT_INCLUDE(FDistanceFieldAtlasParameters, ShadowAtlas)
        SHADER_PARAMETER_STRUCT_INCLUDE(FLightTileIntersectionParameters, ShadowTiles)
        SHADER_PARAMETER(FMatrix44f, TranslatedWorldToShadow)
        SHADER_PARAMETER(float, TwoSidedMeshDistanceBiasScale)
        SHADER_PARAMETER(float, HitShadowDistance)
        SHADER_PARAMETER(uint32, BindingMask)
        SHADER_PARAMETER_STRUCT_INCLUDE(FGlobalDistanceFieldParameters2, GlobalDistanceFieldParameters)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputColor)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReceiverData)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DecalCoverage)
        SHADER_PARAMETER_TEXTURE(TextureCube, SurfaceColorCube)
        SHADER_PARAMETER_TEXTURE(TextureCube, SurfaceDepthCube)
        SHADER_PARAMETER(FVector3f, CameraInCapture)
        SHADER_PARAMETER(FVector3f, ReceiverMin)
        SHADER_PARAMETER(FVector3f, ReceiverMax)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BVHNodes)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BVHTriangles)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BVHInstances)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, TraceOutput)
        SHADER_PARAMETER(FVector3f, CameraInScene)
        SHADER_PARAMETER(FIntPoint, ProbeMin)
        SHADER_PARAMETER(FIntPoint, ProbeSize)
        SHADER_PARAMETER(uint32, TopRoot)
        SHADER_PARAMETER(uint32, ProbeMode)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        const FPermutationDomain Permutation(P.PermutationId);
        return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5) && IsPCPlatform(P.Platform) &&
            (!Permutation.Get<FHitStructure>() || (Permutation.Get<FShadeHits>() && IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM6))) &&
            (!Permutation.Get<FHitSDF>() || (Permutation.Get<FShadeHits>() && !Permutation.Get<FHitVSM>())) &&
            (Permutation.Get<FHitSDF>() == 2 ? DoesPlatformSupportDistanceFieldShadowing(P.Platform)
                : (!Permutation.Get<FAtlasLayout>() && !Permutation.Get<FCompactTiles>())) &&
            (!Permutation.Get<FRetry>() || Permutation.Get<FUseMesh>()) &&
            (!Permutation.Get<FShadeHits>() || Permutation.Get<FUseMesh>()) &&
            (!Permutation.Get<FHitVSM>() || (Permutation.Get<FShadeHits>() && DoesPlatformSupportVirtualShadowMaps(P.Platform))) &&
            (!Permutation.Get<FUseMesh>() || (Permutation.Get<FUseGlobalSDF>() && !Permutation.Get<FUseSurface>() &&
                UseGPUScene(P.Platform, GetMaxSupportedFeatureLevel(P.Platform)))) &&
            (!Permutation.Get<FUseSurface>() || Permutation.Get<FUseGlobalSDF>()) &&
            (!Permutation.Get<FUseGlobalSDF>() || ShouldCompileDistanceFieldShaders(P.Platform));
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& P, FShaderCompilerEnvironment& Env)
    {
        FGlobalShader::ModifyCompilationEnvironment(P, Env);
        if (FPermutationDomain(P.PermutationId).Get<FHitVSM>())
        {
            Env.SetDefine(TEXT("VIRTUAL_SHADOW_MAP"), 1);
            FVirtualShadowMapArray::SetShaderDefines(Env);
        }
    }
};
IMPLEMENT_GLOBAL_SHADER(FTraceCS, "/Engine/Private/DeferredToonBVH.usf", "MainCS", SF_Compute);

// Read completed neighbouring hits across trace workgroup boundaries.
class FMirrorInkCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FMirrorInkCS)
    SHADER_USE_PARAMETER_STRUCT(FMirrorInkCS, FGlobalShader)
    class FMergeInk : SHADER_PERMUTATION_BOOL("TOON_MERGE_MIRROR_INK");
    class FInPlace : SHADER_PERMUTATION_BOOL("TOON_MIRROR_INK_IN_PLACE");
    using FPermutationDomain = TShaderPermutationDomain<FMergeInk, FInPlace>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_STRUCT_INCLUDE(FMirrorReceiverParameters, ReceiverLOD)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, MirrorHits)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, MirrorSource)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, MirrorEnvironment)
        SHADER_PARAMETER(uint32, HasMirrorEnvironment)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PrimaryInk)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, CombinedInk)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, InkOutput)
        SHADER_PARAMETER(FIntPoint, InkMin)
        SHADER_PARAMETER(FIntPoint, InkSize)
        SHADER_PARAMETER(float, InkStrength)
        SHADER_PARAMETER(float, InkExposure)
        SHADER_PARAMETER(uint32, InkPreview)
        SHADER_PARAMETER(uint32, TagMirrorInkForTAA)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        const FPermutationDomain Permutation(P.PermutationId);
        return ShouldCompileDistanceFieldShaders(P.Platform) && IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5)
            && (!Permutation.Get<FInPlace>() || (Permutation.Get<FMergeInk>() && IsPCPlatform(P.Platform)));
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& P, FShaderCompilerEnvironment& Env)
    {
        FGlobalShader::ModifyCompilationEnvironment(P, Env);
        if (FPermutationDomain(P.PermutationId).Get<FInPlace>())
        {
            Env.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
        }
    }
};
IMPLEMENT_GLOBAL_SHADER(FMirrorInkCS, "/Engine/Private/DeferredToonMirrorInk.usf", "MainCS", SF_Compute);

// Mirrors DeferredToonHitLighting.ush. Only the shaded permutation uploads these
// small view-local tables. No lighting is baked into the shared material cache.
struct FToonHitBox
{
    FVector4f Axes[3];
    FVector4f Settings; // style index, region flag, edge falloff, blend weight
    FVector4f Distances;
    FVector4f Curve[4];
};
struct FToonHitStyle
{
    FVector4f Settings; // output mode, band count, shadow threshold, infer metals
    FVector4f Weights[7];
    FVector4f Bands[8];
    FVector4f Palette[56];
};
static_assert(sizeof(FToonHitBox) == 9 * 16 && sizeof(FToonHitStyle) == 72 * 16);

static void FillHitStyle(const FDeferredToonVolumeSceneProxy& V, FToonHitStyle& Style)
{
    static_assert(V.MaterialClassCount == 7 && V.MaxLightBands == 8);
    const bool bClasses = V.MaterialWeights[0].Z > 0;
    // Represent the binary fallback as two ordinary intervals. The first interval
    // is always dark for zero response, even with a zero effective threshold.
    Style.Settings = FVector4f(V.OutputMode, V.LightBandCount ? V.LightBandCount : 2u,
        V.ToonShadowThreshold, bClasses ? V.MaterialWeights[0].W : 0.f);
    if (V.LightBandCount)
    {
        for (uint32 I = 0; I < V.LightBandCount; ++I) { Style.Bands[I] = V.LightBandParams[I]; }
    }
    else
    {
        Style.Bands[0] = FVector4f(0, 0, 0, V.ShadowColorReplaceWeight);
        Style.Bands[1] = FVector4f(V.EffectiveLightThreshold, 1, 0, V.LitColorReplaceWeight);
    }
    for (int32 Id = 0; Id < V.MaterialClassCount; ++Id)
    {
        const int32 Row = bClasses ? Id : 0;
        Style.Weights[Id] = bClasses ? V.MaterialWeights[Row] : FVector4f(V.BaseColorWeight, V.BaseColorWeight, 0, 0);
        FVector4f* Palette = &Style.Palette[Id * V.MaxLightBands];
        if (V.LightBandCount)
        {
            for (uint32 I = 0; I < V.LightBandCount; ++I) { Palette[I] = V.LightBandColors[Row * V.MaxLightBands + I]; }
        }
        else
        {
            const FVector4f Tint = V.MaterialTints[Row];
            Palette[0] = FMath::Lerp(FVector4f(V.ToonDarkColor), Tint, bClasses ? Tint.W : 0.f);
            Palette[1] = FVector4f(V.ToonLitColor);
        }
    }
}

static const FLightSceneProxy* BindHitLighting(FRDGBuilder& GraphBuilder, const FViewInfo& View, FTraceCS::FParameters& P)
{
    const FScene* Scene = View.Family->Scene->GetRenderScene();
    const FLightSceneProxy* ShadowSun = nullptr;
    P.HitSunVSM = INDEX_NONE;
    P.HitLightDirection = P.HitLightColor = FVector3f::ZeroVector;
    for (const FLightSceneInfo* Light : Scene->DirectionalLights)
    {
        if (Light->Id == Scene->ToonMainLightId && Light->ShouldRenderLight(View))
        {
            const auto Sun = GetDeferredLightParameters(View, *Light).LightParameters;
            if (View.Family->EngineShowFlags.DynamicShadows && Light->Proxy->CastsDynamicShadow())
            {
                ShadowSun = Light->Proxy;
            }
            P.HitLightDirection = Sun.Direction;
            P.HitLightColor = Sun.Color * Sun.DiffuseScale;
            // LightGridInjection obtains this id for the current view. Never apply a
            // different directional light's clipmap when the two selectors disagree.
            const auto& Forward = View.ForwardLightingResources;
            if (Forward.SelectedForwardDirectionalLightProxy == Light->Proxy &&
                Forward.ForwardLightUniformParameters && Forward.ForwardLightUniformParameters->HasDirectionalLight)
            {
                P.HitSunVSM = Forward.ForwardLightUniformParameters->DirectionalLightVSM;
            }
            break;
        }
    }

    // The camera frustum and its screen-space region ids do not describe a reflected hit.
    // Keep CollectDeferredToonVolumes' priority order for both overlays and regions.
    TArray<FDeferredToonVolumeSceneProxy*> Volumes;
    static const auto* Enabled = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.Toon.DeferredVolumes"));
    if (Enabled && Enabled->GetValueOnRenderThread() > 0)
    {
        Scene->CollectDeferredToonVolumes(FBox(ForceInit), Volumes);
    }
    TArray<FToonHitBox> Boxes;
    TArray<FToonHitStyle> Styles;
    Boxes.Reserve(Volumes.Num());
    Styles.Reserve(Volumes.Num());
    TMap<FObjectKey, int32> RegionStyles;
    for (const auto* V : Volumes)
    {
        if ((V->OutputMode != 3 && V->OutputMode != 4) || V->BlendWeight <= 0) { continue; }
        const int32* Existing = V->bRegionComposition ? RegionStyles.Find(V->ShadingGroupKey) : nullptr;
        const int32 Style = Existing ? *Existing : Styles.AddZeroed();
        if (!Existing)
        {
            FillHitStyle(*V, Styles[Style]);
            if (V->bRegionComposition) { RegionStyles.Add(V->ShadingGroupKey, Style); }
        }
        auto& Box = Boxes.AddDefaulted_GetRef();
        // Form the translated-world to normalized box transform in double precision.
        FTransform Transform = V->GetWorldTransform();
        Transform.AddToTranslation(View.ViewMatrices.GetPreViewTranslation());
        const FMatrix Inverse = Transform.ToInverseMatrixWithScale();
        for (int32 I = 0; I < 3; ++I)
        {
            const double Extent = FMath::Max(V->LocalBoxExtent[I], 0.0005);
            Box.Axes[I] = FVector4f(Inverse.M[0][I] / Extent, Inverse.M[1][I] / Extent,
                Inverse.M[2][I] / Extent, Inverse.M[3][I] / Extent);
        }
        Box.Distances = GetToonMirrorDistances(View, V->RegionDistanceSettings);
        Box.Settings = FVector4f(Style, V->bRegionComposition ? 1.f : 0.f, V->EdgeFalloff, V->BlendWeight);
        static_assert(FDeferredToonVolumeSceneProxy::CurveSampleCount == 16);
        for (int32 I = 0; I < 16; ++I) { Box.Curve[I / 4][I % 4] = V->FalloffSamples[I]; }
    }
    P.HitBoxCount = Boxes.Num();
    // D3D requires bound SRVs even when the loop is empty.
    if (Boxes.IsEmpty()) { Boxes.AddZeroed(); Styles.AddZeroed(); }
    P.HitBoxes = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("ToonSDF.HitBoxes"), Boxes));
    P.HitStyles = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("ToonSDF.HitStyles"), Styles));
    return ShadowSun;
}

// Unlike a camera shadow frustum this must cover receivers behind the eye.
// Scatter native shadow casters (including Nanite proxies) along the sun axis.
static bool BindMeshShadowTiles(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FLightSceneProxy* Sun, FTraceCS::FParameters& P)
{
    const FScene& Scene = *View.Family->Scene->GetRenderScene();
    const auto& Data = Scene.DistanceFieldSceneData;
    auto& Cache = SharedMeshes.ShadowTiles;
    if (!GShadowScatterTileCulling || !DoesPlatformSupportDistanceFieldShadowing(View.GetShaderPlatform()) ||
        Data.NumObjectsInBuffer == 0 || !Data.DistanceFieldBrickVolumeTexture || !Data.AssetDataBuffer ||
        (GDistanceFieldOffsetDataStructure == 2 ? !Data.IndirectionAtlas : !Data.IndirectionTable))
    {
        Cache = {};
        return false;
    }

    const auto& Info = View.GlobalDistanceFieldInfo;
    const int32 Last = Info.ParameterData.NumGlobalSDFClipmaps - 1;
    const FVector4f Outer = Info.ParameterData.TranslatedCenterAndExtent[Last];
    // Key by the unshifted clipmap. Subtracting the float pre-view offset from
    // the translated center would otherwise change the key during camera motion.
    const FVector Center = Info.Clipmaps.IsValidIndex(Last) ? Info.Clipmaps[Last].Bounds.GetCenter()
        : FVector(Outer.X, Outer.Y, Outer.Z) - View.ViewMatrices.GetPreViewTranslation();
    // Pad by the maximum local refinement reach beyond a coarse GDF intersection.
    const double Radius = FMath::Sqrt(3.0) * Outer.W + 700.0;
    const FMatrix WorldToShadow = FTranslationMatrix(-Center) *
        FRotationMatrix::MakeFromZ(Sun->GetDirection()).GetTransposed() *
        FScaleMatrix(FVector(1.0 / Radius, 1.0 / Radius, -0.5 / Radius)) *
        FTranslationMatrix(FVector(0, 0, 0.5));
    P.TranslatedWorldToShadow = FMatrix44f(FTranslationMatrix(-View.ViewMatrices.GetPreViewTranslation()) * WorldToShadow);
    P.TwoSidedMeshDistanceBiasScale = GDFShadowTwoSidedMeshDistanceBiasScale;
    P.ShadowObjects = DistanceField::SetupObjectBufferParameters(GraphBuilder, Data);
    P.ShadowAtlas = DistanceField::SetupAtlasParameters(GraphBuilder, Data);
    const FVector Eye = View.ViewMatrices.GetViewOrigin();
    const float Scale = GetCachedScalabilityCVars().ViewDistanceScale;
    const bool bAllowCache = CacheShadowTiles.GetValueOnRenderThread() != 0 && GDFShadowCompactCulledObjects &&
        GNumExplicitGPUsForRendering == 1 && !Data.HasPendingUploads();
    if (bAllowCache && Cache.Indices && Cache.WorldToShadow == WorldToShadow && Cache.TileSize == GShadowCullTileWorldSize &&
        Cache.NumObjects == Data.NumObjectsInBuffer && Cache.bShortIndices == Data.CanUse16BitObjectIndices() &&
        Cache.ViewDistanceScale == Scale && Cache.AllowsCamera(Scene, Eye))
    {
        Cache.Bind(GraphBuilder, P.ShadowTiles);
        return true;
    }

    Cache = {};
    RDG_EVENT_SCOPE(GraphBuilder, "ToonSDF.MeshShadowTiles");
    FDistanceFieldCulledObjectBufferParameters Culled;
    const FVector4f Bounds(Outer.X, Outer.Y, Outer.Z, float(Radius) + P.HitShadowDistance);
    CullDistanceFieldObjectsForLight(GraphBuilder, View, Sun, DFPT_SignedDistanceField, WorldToShadow,
        0, nullptr, FVector::ZeroVector, Bounds, float(Radius), /*bCullingForDirectShadowing*/ false,
        /*bCullHeightfieldsNotInAtlas*/ false, P.ShadowObjects, Culled, P.ShadowTiles);
    if (bAllowCache)
    {
        Cache.NumObjects = Data.NumObjectsInBuffer;
        Cache.bShortIndices = Data.CanUse16BitObjectIndices();
        Cache.WorldToShadow = WorldToShadow;
        Cache.ViewOrigin = Eye;
        Cache.TileSize = GShadowCullTileWorldSize;
        Cache.ViewDistanceScale = Scale;
        Cache.GridSize = P.ShadowTiles.ShadowTileListGroupSize;
        Cache.Counts = GraphBuilder.ConvertToExternalBuffer(P.ShadowTiles.ShadowTileNumCulledObjects->GetParent());
        Cache.Offsets = GraphBuilder.ConvertToExternalBuffer(P.ShadowTiles.ShadowTileStartOffsets->GetParent());
        Cache.Indices = GraphBuilder.ConvertToExternalBuffer(P.ShadowTiles.ShadowTileArrayData->GetParent());
    }
    return true;
}

template <typename T>
static void Upload(FRDGBuilder& GraphBuilder, TRefCountPtr<FRDGPooledBuffer>& Buffer, const TCHAR* Name, const TArray<T>& Array)
{
    static_assert(sizeof(T) % 16 == 0);
    const uint32 Bytes = Array.Num() * sizeof(T);
    Buffer = GraphBuilder.ConvertToExternalBuffer(CreateStructuredBuffer(GraphBuilder, Name, 16, Bytes / 16, Array.GetData(), Bytes));
}
}

void SetDeferredToonBVH(FSceneInterface* Scene, TUniquePtr<FToonBVHSnapshot> Data)
{
    check(IsInGameThread());
    ENQUEUE_RENDER_COMMAND(SetToonBVHSnapshot)([Scene, Data = MoveTemp(Data)](FRHICommandListImmediate&) mutable {
        auto& S = ToonBVHDebug::Storage;
        S.Clear();
        if (Scene && Data && !Data->Instances.IsEmpty() && !Data->Triangles.IsEmpty() && Data->Nodes.IsValidIndex(Data->Root))
        {
            S.Owner = Scene;
            S.Root = Data->Root;
            S.Anchor = Data->Anchor;
            S.Pending = MoveTemp(Data);
        }
    });
}

void SetToonSDFSurfaces(FSceneInterface* Scene, TUniquePtr<FToonBVHSnapshot> Data)
{
    check(IsInGameThread());
    ENQUEUE_RENDER_COMMAND(SetToonSDFSurfaces)([Scene, Data = MoveTemp(Data)](FRHICommandListImmediate&) mutable {
        auto& S = ToonBVHDebug::SharedMeshes;
        S.Clear();
        if (Scene && Data && !Data->Triangles.IsEmpty() && !Data->Nodes.IsEmpty() &&
            Data->TriangleAttributes.Num() == Data->Triangles.Num() && !Data->Bindings.IsEmpty() && !Data->Colors.IsEmpty())
        {
            S.Owner = Scene;
            S.Pending = MoveTemp(Data);
        }
    });
}

void InvalidateToonMeshShadowTiles(const FSceneInterface* Scene)
{
    if (ToonBVHDebug::SharedMeshes.Owner == Scene) { ToonBVHDebug::SharedMeshes.ShadowTiles = {}; }
}

bool IsToonSDFObjectGridRequested(const FSceneInterface* Scene)
{
    return Scene && ToonBVHDebug::SharedMeshes.Owner == Scene &&
        ToonBVHDebug::UsesMeshCache(ToonBVHDebug::SDFMode.GetValueOnRenderThread());
}

void SetToonMirrorSurface(FSceneInterface* Scene, FVector Origin, FBox Bounds,
    FTextureRenderTargetResource* BaseColor, FTextureRenderTargetResource* Depth)
{
    check(IsInGameThread());
    // Ordered after both captures. Retain only the shader resources, independent of the temporary components.
    ENQUEUE_RENDER_COMMAND(SetToonMirrorColorCache)([Scene, Origin, Bounds, BaseColor, Depth](FRHICommandListImmediate&)
    {
        auto& Cache = ToonBVHDebug::Surface;
        Cache.Clear();
        if (Scene && BaseColor && Depth)
        {
            Cache.Color = BaseColor->GetShaderResourceTexture();
            Cache.Depth = Depth->GetShaderResourceTexture();
            Cache.Origin = Origin;
            Cache.Bounds = Bounds;
            Cache.Owner = Scene;
        }
    });
}

bool IsToonGlobalSDFDebugRequested()
{
    return ToonBVHDebug::SDFMode.GetValueOnAnyThread() != 0;
}

bool ShouldAllowToonMirrorInkUAV(const FViewInfo& View, bool bCoveragePreview)
{
    using namespace ToonBVHDebug;
    const int32 SDF = SDFMode.GetValueOnRenderThread();
    const int32 Outline = FMath::Clamp(SDFOutline.GetValueOnRenderThread(), 0, 2);
    return ShadesHits(SDF) && !ShowsVisibility(SDF) && (Outline == 1 || (Outline == 2 && bCoveragePreview))
        && SDFOutlineStrength.GetValueOnRenderThread() > 0 && !View.bIsSceneCapture && !View.bIsReflectionCapture
        && View.IsPerspectiveProjection() && IsPCPlatform(View.GetShaderPlatform())
        && UE::PixelFormat::HasCapabilities(PF_FloatRGBA, EPixelFormatCapabilities::AllUAVFlags);
}

static FScreenPassTextureSlice DispatchToonMirrorProbe(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> Textures, bool bSDF, int32 Setting, int32 Request,
    const FVirtualShadowMapArray* ShadowMaps = nullptr, int32 ViewIndex = 0, FRDGTextureRef RegionSelection = nullptr,
    FDeferredToonOutlineInk* OutlineInk = nullptr)
{
    using namespace ToonBVHDebug;
    auto& S = Storage;
    const auto& Field = View.GlobalDistanceFieldInfo.ParameterData;
    if (bSDF ? (!ShouldCompileDistanceFieldShaders(View.GetShaderPlatform()) || Field.NumGlobalSDFClipmaps <= 0 ||
                !Field.PageAtlasTexture || !Field.PageTableTexture || !Field.MipTexture || Field.GlobalDFResolution <= 0)
             : (!S.Owner || S.Owner != View.Family->Scene))
    {
        return Input;
    }
    const auto& SceneTextures = View.GetSceneTextures();
    const auto Emissive = SceneTextures.ToonEmissive;
    FRDGTextureRef Source = Input.TextureSRV->Desc.Texture;
    if (!Emissive || !HasBeenProduced(Emissive) || Source->Desc.Dimension != ETextureDimension::Texture2D ||
        Input.ViewRect != View.ViewRect)
    {
        return Input;
    }
    if (!bSDF && S.Pending)
    {
        Upload(GraphBuilder, S.Nodes, TEXT("ToonBVH.Nodes"), S.Pending->Nodes);
        Upload(GraphBuilder, S.Instances, TEXT("ToonBVH.Instances"), S.Pending->Instances);
        Upload(GraphBuilder, S.Triangles, TEXT("ToonBVH.Triangles"), S.Pending->Triangles);
        S.Pending.Reset();
    }
    auto& Cache = ToonBVHDebug::Surface;
    const bool bSurface = bSDF && Setting >= 7 && Setting <= 9;
    if (bSurface && (Cache.Owner != View.Family->Scene || !Cache.Color || !Cache.Depth)) { return Input; }
    const bool bMesh = bSDF && UsesMeshCache(Setting);
    auto& Mesh = ToonBVHDebug::SharedMeshes;
    if (bMesh && (!Mesh.Owner || Mesh.Owner != View.Family->Scene || !View.GlobalDistanceFieldInfo.PageObjectGridBuffer ||
        !UseGPUScene(View.GetShaderPlatform(), View.GetFeatureLevel()))) { return Input; }
    const int32 ColorRequest = ColorDump.GetValueOnRenderThread();
    const bool bReadColor = (bSurface || bMesh) && ColorRequest > 0 && ColorRequest != LastColorDump;
    if (bReadColor) { Request = ColorRequest; }
    int32& LastRequest = bReadColor ? LastColorDump : (bSDF ? LastSDFDump : S.LastDump);
    const bool bRead = Request > 0 && Request != LastRequest;
    // The tier preview must show the receiver's class even on a nearby mirror.
    if (!bRead && RegionSelection && IsDeferredToonRegionDetailPreviewEnabled()) { return Input; }
    const bool bCoveragePreview = OutlineInk && OutlineInk->IsCoveragePreview();
    // Individual source views must not be overwritten with a shaded mirror.
    if (!bRead && !bCoveragePreview && ShouldPresentDeferredToonDebugView(View)) { return Input; }
    const int32 InkMode = FMath::Clamp(SDFOutline.GetValueOnRenderThread(), 0, 2);
    const float InkStrength = FMath::Clamp(SDFOutlineStrength.GetValueOnRenderThread(), 0.f, 1.f);
    if (!bRead && bCoveragePreview && (!InkMode || InkStrength <= 0)) { return Input; }
    const FIntRect Rect = Input.ViewRect;
    FRDGTextureRef Output =
        GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Source->Desc.Extent, PF_FloatRGBA, FClearValueBinding::None,
                                                             TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable),
                                   bSDF ? TEXT("ToonSDF.Result") : TEXT("ToonBVH.Result"));
    auto* P = GraphBuilder.AllocParameters<FTraceCS::FParameters>();
    P->View = View.ViewUniformBuffer;
    P->SceneTextures = Textures;
    P->ReceiverData = Emissive;
    FRDGTextureRef Decals = SceneTextures.ToonReflectionDecalMask;
    P->DecalCoverage = Decals && HasBeenProduced(Decals) ? Decals : GSystemTextures.GetBlackDummy(GraphBuilder);
    if (bSDF)
    {
        P->GlobalDistanceFieldParameters = SetupGlobalDistanceFieldParameters(Field);
        if (bMesh)
        {
            const auto& Grid = View.GlobalDistanceFieldInfo.PageObjectGridBuffer;
            if (Mesh.Pending)
            {
                Upload(GraphBuilder, Mesh.Nodes, TEXT("ToonSDF.Nodes"), Mesh.Pending->Nodes);
                Upload(GraphBuilder, Mesh.Triangles, TEXT("ToonSDF.Triangles"), Mesh.Pending->Triangles);
                Upload(GraphBuilder, Mesh.Bindings, TEXT("ToonSDF.Bindings"), Mesh.Pending->Bindings);
                Upload(GraphBuilder, Mesh.Attributes, TEXT("ToonSDF.Attributes"), Mesh.Pending->TriangleAttributes);
                Upload(GraphBuilder, Mesh.Colors, TEXT("ToonSDF.Colors"), Mesh.Pending->Colors);
                Mesh.Root = Mesh.Pending->BindingMask;
                Mesh.Pending.Reset();
                UE_LOG(LogTemp, Display, TEXT("ToonSDF surfaces: native object grid %.2f MiB"), Grid->GetSize() / 1048576.);
            }
            P->Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
            P->GlobalDistanceFieldPageObjectGridBuffer = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Grid));
            P->BVHNodes = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Mesh.Nodes));
            P->BVHTriangles = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Mesh.Triangles));
            P->SurfaceBindings = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Mesh.Bindings));
            P->SurfaceAttributes = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Mesh.Attributes));
            P->SurfaceColors = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Mesh.Colors));
            P->BindingMask = Mesh.Root;
        }
        if (bSurface)
        {
            P->SurfaceColorCube = Cache.Color;
            P->SurfaceDepthCube = Cache.Depth;
            P->CameraInCapture = FVector3f(View.ViewMatrices.GetViewOrigin() - Cache.Origin);
            P->ReceiverMin = FVector3f(Cache.Bounds.Min - Cache.Origin);
            P->ReceiverMax = FVector3f(Cache.Bounds.Max - Cache.Origin);
        }
        if (bRead)
        {
            UE_LOG(LogTemp, Display, TEXT("ToonSDF: %d clipmaps, resolution %.0f, first voxel %.2f cm, outer extent %.1f cm"),
                Field.NumGlobalSDFClipmaps, Field.GlobalDFResolution, Field.TranslatedCenterAndExtent[0].W * 2 / Field.GlobalDFResolution,
                Field.TranslatedCenterAndExtent[Field.NumGlobalSDFClipmaps - 1].W);
        }
    }
    else
    {
        P->BVHNodes = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(S.Nodes));
        P->BVHInstances = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(S.Instances));
        P->BVHTriangles = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(S.Triangles));
        P->CameraInScene = FVector3f(View.ViewMatrices.GetViewOrigin() - S.Anchor);
        P->TopRoot = S.Root;
    }
    P->TraceOutput = GraphBuilder.CreateUAV(Output);
    P->ProbeMin = Rect.Min;
    P->ProbeSize = Rect.Size();
    uint32 ReadMode = 10;
    const TCHAR* ReadName = TEXT("Hit");
    if (bReadColor)
    {
        if (Setting == 17) { ReadMode = 18; ReadName = TEXT("Normal"); }
        else if (Setting == 19) { ReadMode = 20; ReadName = TEXT("Retry"); }
        else if (ShowsMaterialProperties(Setting)) { ReadMode = 23; ReadName = TEXT("Material"); }
        else if (ShowsVisibility(Setting)) { ReadMode = 28; ReadName = TEXT("Visibility"); }
        else if (ShadesHits(Setting)) { ReadMode = 25; ReadName = TEXT("Diffuse"); }
        else { ReadMode = 11; ReadName = TEXT("Color"); }
    }
    P->ProbeMode = bRead ? ReadMode : uint32((bSurface || bMesh) ? Setting : FMath::Min(Setting, 6));
    FTraceCS::FPermutationDomain Permutation;
    Permutation.Set<FTraceCS::FUseGlobalSDF>(bSDF);
    Permutation.Set<FTraceCS::FUseSurface>(bSurface);
    Permutation.Set<FTraceCS::FUseMesh>(bMesh);
    Permutation.Set<FTraceCS::FRetry>(bMesh && Setting != 12 ? FMath::Clamp(SDFRetry.GetValueOnRenderThread(), 0, 2) : 0);
    const bool bShadeHits = bMesh && ShadesHits(Setting);
    Permutation.Set<FTraceCS::FShadeHits>(bShadeHits);
    const FLightSceneProxy* Sun = bShadeHits ? BindHitLighting(GraphBuilder, View, *P) : nullptr;
    P->HitShadowDistance = 35000.0f;
    const bool bMeshShadow = Sun && WantsMeshShadow(Setting) && BindMeshShadowTiles(GraphBuilder, View, Sun, *P);
    Permutation.Set<FTraceCS::FHitSDF>(bMeshShadow ? 2 : (Sun && WantsGlobalShadow(Setting) ? 1 : 0));
    Permutation.Set<FTraceCS::FCompactTiles>(bMeshShadow && GDFShadowCompactCulledObjects != 0);
    Permutation.Set<FTraceCS::FAtlasLayout>(bMeshShadow ? GDistanceFieldOffsetDataStructure : 0);
    const bool bSampleVSM = bShadeHits && WantsHitVSM(Setting) && P->HitSunVSM >= 0 &&
        DoesPlatformSupportVirtualShadowMaps(View.GetShaderPlatform()) && ShadowMaps && ShadowMaps->IsEnabled() &&
        ShadowMaps->IsAllocated() && ShadowMaps->GetUniformBuffer(ViewIndex);
    Permutation.Set<FTraceCS::FHitVSM>(bSampleVSM);
    if (bSampleVSM) { P->HitShadowMaps = ShadowMaps->GetSamplingParameters(GraphBuilder, ViewIndex); }
    if (bReadColor && WantsHitVSM(Setting))
    {
        UE_LOG(LogTemp, Display, TEXT("ToonSDF VSM: view %d, sun map %d, sampling %d"), ViewIndex, P->HitSunVSM, int32(bSampleVSM));
    }
    const int32 StructureMode = SDFStructure.GetValueOnRenderThread();
    const FToonStructureView* Structure = bShadeHits && !ShowsVisibility(Setting) && StructureMode > 0 &&
        View.GetFeatureLevel() >= ERHIFeatureLevel::SM6 ? PrepareToonStructureLighting(GraphBuilder, View) : nullptr;
    const bool bUseStructure = Structure && Structure->Shading == 1 && !Structure->PhysicalSections.IsEmpty() &&
        uint32(Structure->PhysicalSections.Num()) == Structure->Receivers.ToonVSMRowCount;
    Permutation.Set<FTraceCS::FHitStructure>(bUseStructure ? (StructureMode >= 4 ? 2 : 1) : 0);
    if (bUseStructure)
    {
        P->MirrorRows = Structure->Receivers;
        P->HitStructureMode = FMath::Min(StructureMode, 5);
        P->HitStructureWidths = Structure->WidthRange;
        P->HitSections = GraphBuilder.CreateSRV(CreateStructuredBuffer(
            GraphBuilder, TEXT("ToonSDF.HitSections"), MakeConstArrayView(Structure->PhysicalSections)));
    }
    const bool bStructureDebug = bUseStructure && (P->HitStructureMode == 3 || P->HitStructureMode == 5);
    P->HitHoleFill = bShadeHits && !ShowsVisibility(Setting) && !bStructureDebug && Permutation.Get<FTraceCS::FRetry>() == 2
        ? FMath::Clamp(SDFHoleFill.GetValueOnRenderThread(), 0, 2) : 0;
    const bool bBeauty = bShadeHits && !ShowsVisibility(Setting) && !bStructureDebug && P->HitHoleFill != 2;
    if (bShadeHits)
    {
        const bool bAllowFar = bBeauty && GetToonFarStructureMode(View) != 0;
        P->HitFarMode = bAllowFar ? FMath::Clamp(SDFFarBuildings.GetValueOnRenderThread(), 0, 2) : 0;
        P->HitTierTransition = GetDeferredToonTierTransition();
        P->HitWindowPixels = GetToonMirrorWindowPixels();
        P->HitWindowHeader = 0;
        P->HitWindowOrigin = FVector3f::ZeroVector;
        TConstArrayView<FVector4f> Grid;
        if (P->HitFarMode && P->HitWindowPixels > 0)
        {
            Grid = GetToonMirrorWindowGrid(View, P->HitWindowOrigin, P->HitWindowHeader);
        }
        P->HitWindows = GraphBuilder.CreateSRV(Grid.IsEmpty()
            ? GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FVector4f))
            : CreateStructuredBuffer(GraphBuilder, TEXT("ToonSDF.HitWindows"), Grid));
    }
    // Never change the alpha/status contract of diagnostic modes or readbacks.
    const bool bComposite = bBeauty && !bRead && P->HitFarMode != 2;
    const bool bUseReceiverLOD = bComposite && RegionSelection != nullptr;
    P->ReceiverLOD.MirrorRegionSelection = bUseReceiverLOD ? RegionSelection : GSystemTextures.GetBlackDummy(GraphBuilder);
    P->ReceiverLOD.UseMirrorReceiverLOD = bUseReceiverLOD;
    const bool bMirrorPreview = InkMode == 2 && !bCoveragePreview;
    const bool bInk = bComposite && InkMode && (InkStrength > 0 || bMirrorPreview);
    if (bCoveragePreview && !bComposite && !bRead) { return Input; }
    // In 120, trace with the receiver's original sky color. MirrorInk still needs the
    // current Source for merging the primary mask on the inline path.
    P->InputColor = bInk && bCoveragePreview ? OutlineInk->CoveragePreviewSource : Source;
    P->HitInk = bInk ? 1u : 0u;
    TShaderMapRef<FTraceCS> Shader(View.ShaderMap, Permutation);
    FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Toon%s Mode%d %dx%d", bSDF ? TEXT("SDF") : TEXT("BVH"), P->ProbeMode, Rect.Width(), Rect.Height()),
                                 Shader, P, FComputeShaderUtils::GetGroupCount(Rect.Size(), FIntPoint(8, 8)));
    if (bInk)
    {
        auto* Ink = GraphBuilder.AllocParameters<FMirrorInkCS::FParameters>();
        Ink->ReceiverLOD = P->ReceiverLOD;
        Ink->MirrorHits = Output;
        Ink->MirrorSource = Source;
        // The receiver's own lighting bands are not cloud boundaries.
        FRDGTextureRef Environment = SceneTextures.ToonIndirectSpecular;
        Ink->HasMirrorEnvironment = Environment && HasBeenProduced(Environment);
        Ink->MirrorEnvironment = Ink->HasMirrorEnvironment ? Environment : GSystemTextures.GetBlackDummy(GraphBuilder);
        Ink->InkMin = Rect.Min;
        Ink->InkSize = Rect.Size();
        Ink->InkStrength = InkStrength;
        Ink->InkExposure = View.PreExposure;
        const bool bMerge = !bMirrorPreview && OutlineInk && OutlineInk->Texture.IsValid()
            && OutlineInk->Texture.ViewRect == Rect;
        // Without a separate ink target, debug 120 is already in pre-exposed scene color.
        Ink->InkPreview = bMirrorPreview ? 1u : (bCoveragePreview && !bMerge ? 2u : 0u);
        bool bInPlace = false;
        if (bMerge)
        {
            Ink->TagMirrorInkForTAA = View.AntiAliasingMethod == AAM_TemporalAA;
            FRDGTextureRef Target = OutlineInk->Texture.Texture;
            // The producer opts in after checking typed UAV support. Bind a single read/write
            // UAV here, never simultaneous SRV and UAV views of the same subresource.
            bInPlace = EnumHasAnyFlags(Target->Desc.Flags, TexCreate_UAV) && Target->Desc.Format == PF_FloatRGBA
                && UE::PixelFormat::HasCapabilities(PF_FloatRGBA, EPixelFormatCapabilities::AllUAVFlags);
            if (!bInPlace)
            {
                Ink->PrimaryInk = Target;
                Target = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Target->Desc.Extent, PF_FloatRGBA,
                    FClearValueBinding::Transparent, TexCreate_ShaderResource | TexCreate_UAV), TEXT("ToonSDF.CombinedInk"));
                OutlineInk->Texture = FScreenPassTexture(Target, Rect);
            }
            Ink->CombinedInk = GraphBuilder.CreateUAV(Target);
            OutlineInk->MirrorSettingsHash = HashCombineFast(GetTypeHash(InkStrength), GetTypeHash(Setting));
        }
        Output = GraphBuilder.CreateTexture(Output->Desc, TEXT("ToonSDF.Inked"));
        Ink->InkOutput = GraphBuilder.CreateUAV(Output);
        FMirrorInkCS::FPermutationDomain InkPermutation;
        InkPermutation.Set<FMirrorInkCS::FMergeInk>(bMerge);
        InkPermutation.Set<FMirrorInkCS::FInPlace>(bInPlace);
        TShaderMapRef<FMirrorInkCS> InkShader(View.ShaderMap, InkPermutation);
        FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("ToonSDF.MirrorInk"), InkShader, Ink,
            FComputeShaderUtils::GetGroupCount(Rect.Size(), FIntPoint(8, 8)));
    }
    if (!bRead)
    {
        return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output, Rect));
    }
    LastRequest = Request;
    AddReadbackTexturePass(
        GraphBuilder, RDG_EVENT_NAME("ToonMirror.Readback"), Output, [Output, Rect, Request, bSDF, ReadName](FRHICommandListImmediate& RHICmdList) {
            TArray<FFloat16Color> Pixels;
            RHICmdList.ReadSurfaceFloatData(Output->GetRHI(), Rect, Pixels, CubeFace_PosX, 0, 0);
            const FString File = FPaths::ProjectSavedDir() /
                                 FString::Printf(TEXT("Toon%s/%s_%d_%dx%d.rgba16f"), bSDF ? TEXT("SDF") : TEXT("BVH"),
                                    ReadName, Request, Rect.Width(), Rect.Height());
            if (Pixels.Num() != Rect.Width() * Rect.Height() ||
                !FFileHelper::SaveArrayToFile(
                    TArrayView<const uint8>(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FFloat16Color)),
                    *File))
            {
                UE_LOG(LogTemp, Warning, TEXT("Toon mirror: failed to write hit readback to %s"), *File);
            }
        });
    return Input;
}

FScreenPassTextureSlice AddToonBVHDebugPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> Textures, const FVirtualShadowMapArray* ShadowMaps, int32 ViewIndex,
    FRDGTextureRef RegionSelection, FDeferredToonOutlineInk& OutlineInk)
{
    using namespace ToonBVHDebug;
    const int32 BVH = ToonBVHDebug::Mode.GetValueOnRenderThread();
    const int32 SDF = SDFMode.GetValueOnRenderThread();
    if (!WantsMeshShadow(SDF) && SharedMeshes.ShadowTiles.Indices) { SharedMeshes.ShadowTiles = {}; }
    if ((BVH <= 0 && SDF <= 0) || View.bIsSceneCapture || View.bIsReflectionCapture || !View.IsPerspectiveProjection() ||
        View.GetFeatureLevel() < ERHIFeatureLevel::SM5 || !IsPCPlatform(View.GetShaderPlatform()) || !Input.IsValid())
    {
        return Input;
    }
    const int32 BVHRequest = Dump.GetValueOnRenderThread();
    const int32 SDFRequest = SDFDump.GetValueOnRenderThread();
    // Paired readback compares the same GBuffer samples, including the exact temporal jitter.
    if (SDF > 0 && SDFRequest > 0 && SDFRequest != LastSDFDump)
    {
        if (BVHRequest > 0 && BVHRequest != Storage.LastDump)
        {
            DispatchToonMirrorProbe(GraphBuilder, View, Input, Textures, false, BVH, BVHRequest);
        }
        // Keep geometry readbacks independent of surface availability, including paired color validation.
        if ((SDF >= 7 && SDF <= 9) || UsesMeshCache(SDF))
        {
            DispatchToonMirrorProbe(GraphBuilder, View, Input, Textures, true, 3, SDFRequest);
            const int32 ColorRequest = ColorDump.GetValueOnRenderThread();
            if (ColorRequest <= 0 || ColorRequest == LastColorDump) { return Input; }
        }
    }
    return DispatchToonMirrorProbe(GraphBuilder, View, Input, Textures, SDF > 0, SDF > 0 ? SDF : BVH,
        SDF > 0 ? SDFRequest : BVHRequest, ShadowMaps, ViewIndex, RegionSelection, &OutlineInk);
}
#endif
