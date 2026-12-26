#include "PostProcess/DeferredToonBVHDebug.h"

#if WITH_EDITOR
#include "DeferredToonBVH.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "GlobalDistanceFieldParameters.h"
#include "GlobalRenderResources.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneTextureParameters.h"
#include "TextureResource.h"

namespace ToonBVHDebug
{
static TAutoConsoleVariable<int32> Mode(
    TEXT("r.Toon.BVH"), 0,
    TEXT("Editor snapshot: run Toon.BVH.Build first. 0 off, 1 receiver mask, 2 instance / slot, 3 distance, 4 offscreen, 5 normals, 6 bands."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> SDFMode(
    TEXT("r.Toon.SDF"), 0,
    TEXT("Editor global distance field probe. -1 maintain, 0 off, 1 mask, 2 clipmaps, 3 distance, 4 offscreen, 5 normals, 6 bands. After Toon.SDF.Capture: 7 base color, 8 tinted bands, 9 validity. Positive modes override r.Toon.BVH."),
    ECVF_RenderThreadSafe);
static TAutoConsoleVariable<int32> ColorDump(TEXT("r.Toon.SDF.ColorDump"), 0,
    TEXT("New positive id reads back linear RGB and validity in modes 7-9 to Saved/ToonSDF."), ECVF_RenderThreadSafe);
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

class FStorage : public FRenderResource
{
public:
    FSceneInterface* Owner = nullptr;
    TUniquePtr<FToonBVHSnapshot> Pending;
    TRefCountPtr<FRDGPooledBuffer> Nodes, Triangles, Instances;
    FVector Anchor = FVector::ZeroVector;
    uint32 Root = 0;
    int32 LastDump = 0;
    void Clear()
    {
        Owner = nullptr;
        Pending.Reset();
        Nodes.SafeRelease();
        Triangles.SafeRelease();
        Instances.SafeRelease();
        LastDump = 0;
    }
    virtual void ReleaseRHI() override { Clear(); }
};
static TGlobalResource<FStorage> Storage;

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

class FTraceCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FTraceCS)
    SHADER_USE_PARAMETER_STRUCT(FTraceCS, FGlobalShader)
    class FUseGlobalSDF : SHADER_PERMUTATION_BOOL("TOON_USE_GLOBAL_SDF");
    class FUseSurface : SHADER_PERMUTATION_BOOL("TOON_USE_SURFACE_CACHE");
    using FPermutationDomain = TShaderPermutationDomain<FUseGlobalSDF, FUseSurface>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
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
            (!Permutation.Get<FUseSurface>() || Permutation.Get<FUseGlobalSDF>()) &&
            (!Permutation.Get<FUseGlobalSDF>() || ShouldCompileDistanceFieldShaders(P.Platform));
    }
};
IMPLEMENT_GLOBAL_SHADER(FTraceCS, "/Engine/Private/DeferredToonBVH.usf", "MainCS", SF_Compute);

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

static FScreenPassTextureSlice DispatchToonMirrorProbe(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> Textures, bool bSDF, int32 Setting, int32 Request)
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
    const int32 ColorRequest = ColorDump.GetValueOnRenderThread();
    const bool bReadColor = bSurface && ColorRequest > 0 && ColorRequest != LastColorDump;
    if (bReadColor) { Request = ColorRequest; }
    int32& LastRequest = bReadColor ? LastColorDump : (bSDF ? LastSDFDump : S.LastDump);
    const bool bRead = Request > 0 && Request != LastRequest;
    const FIntRect Rect = Input.ViewRect;
    FRDGTextureRef Output =
        GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Source->Desc.Extent, PF_FloatRGBA, FClearValueBinding::None,
                                                             TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable),
                                   bSDF ? TEXT("ToonSDF.Result") : TEXT("ToonBVH.Result"));
    auto* P = GraphBuilder.AllocParameters<FTraceCS::FParameters>();
    P->View = View.ViewUniformBuffer;
    P->SceneTextures = Textures;
    P->InputColor = Source;
    P->ReceiverData = Emissive;
    FRDGTextureRef Decals = SceneTextures.ToonReflectionDecalMask;
    P->DecalCoverage = Decals && HasBeenProduced(Decals) ? Decals : GSystemTextures.GetBlackDummy(GraphBuilder);
    if (bSDF)
    {
        P->GlobalDistanceFieldParameters = SetupGlobalDistanceFieldParameters(Field);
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
    P->ProbeMode = bRead ? (bReadColor ? 11u : 10u) : uint32(bSurface ? Setting : FMath::Min(Setting, 6));
    FTraceCS::FPermutationDomain Permutation;
    Permutation.Set<FTraceCS::FUseGlobalSDF>(bSDF);
    Permutation.Set<FTraceCS::FUseSurface>(bSurface);
    TShaderMapRef<FTraceCS> Shader(View.ShaderMap, Permutation);
    FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Toon%s Mode%d %dx%d", bSDF ? TEXT("SDF") : TEXT("BVH"), P->ProbeMode, Rect.Width(), Rect.Height()),
                                 Shader, P, FComputeShaderUtils::GetGroupCount(Rect.Size(), FIntPoint(8, 8)));
    if (!bRead)
    {
        return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output, Rect));
    }
    LastRequest = Request;
    AddReadbackTexturePass(
        GraphBuilder, RDG_EVENT_NAME("ToonMirror.Readback"), Output, [Output, Rect, Request, bSDF, bReadColor](FRHICommandListImmediate& RHICmdList) {
            TArray<FFloat16Color> Pixels;
            RHICmdList.ReadSurfaceFloatData(Output->GetRHI(), Rect, Pixels, CubeFace_PosX, 0, 0);
            const FString File = FPaths::ProjectSavedDir() /
                                 FString::Printf(TEXT("Toon%s/%s_%d_%dx%d.rgba16f"), bSDF ? TEXT("SDF") : TEXT("BVH"),
                                    bReadColor ? TEXT("Color") : TEXT("Hit"), Request, Rect.Width(), Rect.Height());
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
                                            TRDGUniformBufferRef<FSceneTextureUniformParameters> Textures)
{
    using namespace ToonBVHDebug;
    const int32 BVH = ToonBVHDebug::Mode.GetValueOnRenderThread();
    const int32 SDF = SDFMode.GetValueOnRenderThread();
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
        if (SDF >= 7 && SDF <= 9)
        {
            DispatchToonMirrorProbe(GraphBuilder, View, Input, Textures, true, 3, SDFRequest);
            const int32 ColorRequest = ColorDump.GetValueOnRenderThread();
            if (ColorRequest <= 0 || ColorRequest == LastColorDump) { return Input; }
        }
    }
    return DispatchToonMirrorProbe(GraphBuilder, View, Input, Textures, SDF > 0, SDF > 0 ? SDF : BVH, SDF > 0 ? SDFRequest : BVHRequest);
}
#endif
