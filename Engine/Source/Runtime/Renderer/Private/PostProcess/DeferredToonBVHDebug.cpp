#include "PostProcess/DeferredToonBVHDebug.h"

#if WITH_EDITOR
#include "DeferredToonBVH.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "GlobalRenderResources.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneTextureParameters.h"

namespace ToonBVHDebug
{
static TAutoConsoleVariable<int32> Mode(
    TEXT("r.Toon.BVH"), 0,
    TEXT("Editor snapshot: run Toon.BVH.Build first. 0 off, 1 receiver mask, 2 instance / slot, 3 distance, 4 offscreen, 5 normals."),
    ECVF_RenderThreadSafe);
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

class FTraceCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FTraceCS)
    SHADER_USE_PARAMETER_STRUCT(FTraceCS, FGlobalShader)
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputColor)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReceiverData)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DecalCoverage)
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
        return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5) && IsPCPlatform(P.Platform);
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

FScreenPassTextureSlice AddToonBVHDebugPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input,
                                            TRDGUniformBufferRef<FSceneTextureUniformParameters> Textures)
{
    using namespace ToonBVHDebug;
    const int32 Setting = ToonBVHDebug::Mode.GetValueOnRenderThread();
    auto& S = Storage;
    if (Setting <= 0 || !S.Owner || S.Owner != View.Family->Scene || View.bIsSceneCapture || View.bIsReflectionCapture ||
        !View.IsPerspectiveProjection() || View.GetFeatureLevel() < ERHIFeatureLevel::SM5 || !IsPCPlatform(View.GetShaderPlatform()) ||
        !Input.IsValid())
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
    if (S.Pending)
    {
        Upload(GraphBuilder, S.Nodes, TEXT("ToonBVH.Nodes"), S.Pending->Nodes);
        Upload(GraphBuilder, S.Instances, TEXT("ToonBVH.Instances"), S.Pending->Instances);
        Upload(GraphBuilder, S.Triangles, TEXT("ToonBVH.Triangles"), S.Pending->Triangles);
        S.Pending.Reset();
    }
    const int32 Request = Dump.GetValueOnRenderThread();
    const bool bRead = Request > 0 && Request != S.LastDump;
    const FIntRect Rect = Input.ViewRect;
    FRDGTextureRef Output =
        GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Source->Desc.Extent, PF_FloatRGBA, FClearValueBinding::None,
                                                             TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable),
                                   TEXT("ToonBVH.Result"));
    auto* P = GraphBuilder.AllocParameters<FTraceCS::FParameters>();
    P->View = View.ViewUniformBuffer;
    P->SceneTextures = Textures;
    P->InputColor = Source;
    P->ReceiverData = Emissive;
    FRDGTextureRef Decals = SceneTextures.ToonReflectionDecalMask;
    P->DecalCoverage = Decals && HasBeenProduced(Decals) ? Decals : GSystemTextures.GetBlackDummy(GraphBuilder);
    P->BVHNodes = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(S.Nodes));
    P->BVHInstances = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(S.Instances));
    P->BVHTriangles = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(S.Triangles));
    P->TraceOutput = GraphBuilder.CreateUAV(Output);
    P->CameraInScene = FVector3f(View.ViewMatrices.GetViewOrigin() - S.Anchor);
    P->ProbeMin = Rect.Min;
    P->ProbeSize = Rect.Size();
    P->TopRoot = S.Root;
    P->ProbeMode = bRead ? 6u : uint32(FMath::Min(Setting, 5));
    TShaderMapRef<FTraceCS> Shader(View.ShaderMap);
    FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("ToonBVH Mode%d %dx%d", P->ProbeMode, Rect.Width(), Rect.Height()),
                                 Shader, P, FComputeShaderUtils::GetGroupCount(Rect.Size(), FIntPoint(8, 8)));
    if (!bRead)
    {
        return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output, Rect));
    }
    S.LastDump = Request;
    AddReadbackTexturePass(
        GraphBuilder, RDG_EVENT_NAME("ToonBVH.Readback"), Output, [Output, Rect, Request](FRHICommandListImmediate& RHICmdList) {
            TArray<FFloat16Color> Pixels;
            RHICmdList.ReadSurfaceFloatData(Output->GetRHI(), Rect, Pixels, CubeFace_PosX, 0, 0);
            const FString File = FPaths::ProjectSavedDir() /
                                 FString::Printf(TEXT("ToonBVH/Hit_%d_%dx%d.rgba16f"), Request, Rect.Width(), Rect.Height());
            if (Pixels.Num() != Rect.Width() * Rect.Height() ||
                !FFileHelper::SaveArrayToFile(
                    TArrayView<const uint8>(reinterpret_cast<const uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FFloat16Color)),
                    *File))
            {
                UE_LOG(LogTemp, Warning, TEXT("ToonBVH: failed to write hit readback to %s"), *File);
            }
        });
    return Input;
}
#endif
