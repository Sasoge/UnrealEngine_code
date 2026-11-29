#include "PostProcess/DeferredToonStroke.h"
#include "DeferredToonStrokeViewData.h"
#include "ScenePrivate.h"
#include "CommonRenderResources.h"
#include "PipelineStateCache.h"
#include "RenderGraphUtils.h"

namespace
{
struct FStrokeInkHistory
{
    TRefCountPtr<IPooledRenderTarget> Texture;
    FIntRect ROI;
    FIntRect ViewRect;
    uint32 Frame;
    int32 RasterStep;
    float Taper;
    float Pen;
    float Width;
    uint32 Sources;
};
TMap<uint32, FStrokeInkHistory> StrokeInkHistories;
FSceneInterface* StrokeScene=nullptr;
TSharedPtr<const FDeferredToonStrokeMesh, ESPMode::ThreadSafe> StrokeMesh;
FTransform StrokeTransform;
}

void SetDeferredToonStrokeTarget(FSceneInterface* Scene,
    TSharedPtr<const FDeferredToonStrokeMesh, ESPMode::ThreadSafe> Mesh, const FTransform& Transform)
{
    check(IsInGameThread());
    ENQUEUE_RENDER_COMMAND(UpdateToonStrokeTarget)([Scene,Mesh=MoveTemp(Mesh),Transform](FRHICommandListImmediate&)
    {
        StrokeInkHistories.Reset();
        StrokeScene=Scene;
        StrokeMesh=Mesh;
        StrokeTransform=Transform;
    });
}

namespace
{
TAutoConsoleVariable<int32> CVarToonStrokePreview(TEXT("r.Toon.Stroke.Preview"),0,
    TEXT("Editor target only. 0 off, 1 oriented contour pixels, 2 arc length, 3 tapered coverage, 4 scene overlay."),ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarToonStrokeSources(TEXT("r.Toon.Stroke.Sources"), 7,
    TEXT("Preview sources: 1 geometry, 2 direct diffuse, 4 highlight, 8 material AO, 16 AO, 32 indirect diffuse, 64 reflection, 128 shadow texture."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarToonStrokeWidth(TEXT("r.Toon.Stroke.Width"), 2.f,
    TEXT("Base brush width in input pixels, 0 to 4. Applied before nib shaping and taper."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarToonStrokeTaper(TEXT("r.Toon.Stroke.Taper"),8.f,TEXT("End taper in input pixels; zero for uniform width."),ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarToonStrokePen(TEXT("r.Toon.Stroke.Pen"), 1.f,
    TEXT("Nib and pressure influence, 0 for a round uniform body, 1 for full pen shaping."), ECVF_RenderThreadSafe);

BEGIN_SHADER_PARAMETER_STRUCT(FComputeParams,)
    SHADER_PARAMETER(FUintVector2,size)
    SHADER_PARAMETER(uint32,rasterStep)
    SHADER_PARAMETER(FIntPoint,roiMin)
    SHADER_PARAMETER(FIntPoint,viewMin)
    SHADER_PARAMETER(FIntPoint,viewSize)
    SHADER_PARAMETER(FMatrix44f,localToClip)
    SHADER_PARAMETER(FVector3f,eye)
    SHADER_PARAMETER(uint32,reverseWinding)
    SHADER_PARAMETER(uint32,edgeCount)
    SHADER_PARAMETER(uint32,capacity)
    SHADER_PARAMETER(uint32,stride)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D,contour)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float3>,vertices)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>,edges)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,scanIn)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>,listIn)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>,inputPos)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>,arcIn)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>,counts)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>,projected)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>,scanOut)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>,nextEdge)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>,prevEdge)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>,heads)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>,bases)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>,total)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>,listOut)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>,rings)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float2>,positions)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float2>,tangents)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>,keep)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>,rejected)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>,arcOut)
END_SHADER_PARAMETER_STRUCT()

#define STROKE_CS(Entry,File) \
class FStroke##Entry : public FGlobalShader { public: \
    DECLARE_GLOBAL_SHADER(FStroke##Entry); SHADER_USE_PARAMETER_STRUCT(FStroke##Entry,FGlobalShader); \
    using FParameters=FComputeParams; \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P) { return IsPCPlatform(P.Platform) && IsFeatureLevelSupported(P.Platform,ERHIFeatureLevel::SM6); } }; \
IMPLEMENT_GLOBAL_SHADER(FStroke##Entry,"/Engine/Private/DeferredToonStroke/" File ".usf",#Entry,SF_Compute);
STROKE_CS(Extract,"Contour")
STROKE_CS(ScanCounts,"Contour")
STROKE_CS(Link,"Strokes")
STROKE_CS(FindHead,"Strokes")
STROKE_CS(StartRank,"Strokes")
STROKE_CS(Rank,"Strokes")
STROKE_CS(Allocate,"Strokes")
STROKE_CS(Serialize,"Strokes")
STROKE_CS(Smooth,"Strokes")
STROKE_CS(FitAndVote,"Strokes")
STROKE_CS(CountRejected,"Strokes")
STROKE_CS(StartArc,"Strokes")
STROKE_CS(ScanArc,"Strokes")
#undef STROKE_CS

class FStrokeArgsCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FStrokeArgsCS);
    SHADER_USE_PARAMETER_STRUCT(FStrokeArgsCS,FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,CountSource)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>,DrawArgs)
        SHADER_PARAMETER(uint32,last)
        SHADER_PARAMETER(uint32,multiplier)
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FStrokeArgsCS,"/Engine/Private/DeferredToonStroke/DrawArgs.usf","MainCS",SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FStrokeDrawParameters,)
    SHADER_PARAMETER(FUintVector2,size)
    SHADER_PARAMETER(uint32,rasterStep)
    SHADER_PARAMETER(FIntPoint,roiMin)
    SHADER_PARAMETER(FIntPoint,viewMin)
    SHADER_PARAMETER(FIntPoint,viewSize)
    SHADER_PARAMETER(uint32,edgeCount)
    SHADER_PARAMETER(FIntPoint,inkSize)
    SHADER_PARAMETER(FVector2f,projectionJitter)
    SHADER_PARAMETER(FMatrix44f,surfaceToClip)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float3>,surfaceVertices)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,surfaceIndices)
    SHADER_PARAMETER(float,pen)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D,contour)
    SHADER_PARAMETER(float,fullWidth)
    SHADER_PARAMETER(float,taper)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D,sceneDepth)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,DrawOffsets)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>,DrawProjected)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,DrawTotal)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint4>,DrawRings)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,DrawRejected)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,DrawKeep)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>,DrawTangents)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float2>,inputPos)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>,arcIn)
    RDG_BUFFER_ACCESS(IndirectArgs,ERHIAccess::IndirectArgs)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()
#define STROKE_DRAW(Name,File,Frequency) \
class FStroke##Name : public FGlobalShader { public: \
    DECLARE_GLOBAL_SHADER(FStroke##Name); SHADER_USE_PARAMETER_STRUCT(FStroke##Name,FGlobalShader); \
    using FParameters=FStrokeDrawParameters; \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P) { return IsPCPlatform(P.Platform) && IsFeatureLevelSupported(P.Platform,ERHIFeatureLevel::SM6); } }; \
IMPLEMENT_GLOBAL_SHADER(FStroke##Name,"/Engine/Private/DeferredToonStroke/" File ".usf",#Name,Frequency);
STROKE_DRAW(SurfaceVS,"Surface",SF_Vertex)
STROKE_DRAW(SurfacePS,"Surface",SF_Pixel)
STROKE_DRAW(PixelVS,"Contour",SF_Vertex)
STROKE_DRAW(PixelPS,"Contour",SF_Pixel)
STROKE_DRAW(BrushVS,"Strokes",SF_Vertex)
STROKE_DRAW(BrushPS,"Strokes",SF_Pixel)
#undef STROKE_DRAW

template<class TVS,class TPS>
void DrawStrips(FRDGBuilder& G,const FViewInfo& View,FStrokeDrawParameters* P,FIntPoint Extent,bool bPoints,uint32 SurfaceTriangles=0)
{
    TShaderMapRef<TVS> VS(View.ShaderMap);
    TShaderMapRef<TPS> PS(View.ShaderMap);
    ClearUnusedGraphResources(VS,PS,P);
    G.AddPass(RDG_EVENT_NAME("StrokeGen %s",SurfaceTriangles?TEXT("TargetSurface"):(bPoints?TEXT("ContourPixels"):TEXT("BrushStrips"))),P,ERDGPassFlags::Raster,
        [P,Extent,VS,PS,bPoints,SurfaceTriangles](FRHICommandList& Cmd)
        {
            FGraphicsPipelineStateInitializer State;
            Cmd.ApplyCachedRenderTargets(State);
            Cmd.SetViewport(0,0,0,Extent.X,Extent.Y,1);
            // Overlapping segments represent the same ink. Retain their strongest coverage.
            State.BlendState=(bPoints || SurfaceTriangles) ? TStaticBlendState<>::GetRHI() :
                TStaticBlendState<CW_RGBA,BO_Max,BF_One,BF_One,BO_Max,BF_One,BF_One>::GetRHI();
            State.RasterizerState=TStaticRasterizerState<FM_Solid,CM_None>::GetRHI();
            State.DepthStencilState=bPoints?TStaticDepthStencilState<true,CF_GreaterEqual>::GetRHI():TStaticDepthStencilState<false,CF_Always>::GetRHI();
            State.PrimitiveType=bPoints?PT_PointList:PT_TriangleList;
            State.BoundShaderState.VertexDeclarationRHI=GEmptyVertexDeclaration.VertexDeclarationRHI;
            State.BoundShaderState.VertexShaderRHI=VS.GetVertexShader();
            State.BoundShaderState.PixelShaderRHI=PS.GetPixelShader();
            SetGraphicsPipelineState(Cmd,State,0);
            SetShaderParameters(Cmd,VS,VS.GetVertexShader(),*P);
            SetShaderParameters(Cmd,PS,PS.GetPixelShader(),*P);
            if (SurfaceTriangles) { Cmd.DrawPrimitive(0, SurfaceTriangles, 1); }
            else { Cmd.DrawPrimitiveIndirect(P->IndirectArgs->GetRHI(),0); }
        });
}

class FStrokeStableInkPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FStrokeStableInkPS);
    SHADER_USE_PARAMETER_STRUCT(FStrokeStableInkPS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER(FIntPoint, roiMin)
        SHADER_PARAMETER(FIntPoint, viewMin)
        SHADER_PARAMETER(FIntPoint, viewSize)
        SHADER_PARAMETER(FIntPoint, previousMin)
        SHADER_PARAMETER(FIntPoint, previousSize)
        SHADER_PARAMETER(uint32, historyValid)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, CurrentInk)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PreviousInk)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Depth)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FStrokeStableInkPS,"/Engine/Private/DeferredToonStroke/StableInk.usf","MainPS",SF_Pixel);

FRDGTextureRef StabilizeStrokeInk(FRDGBuilder& G, const FViewInfo& View, FRDGTextureRef Ink,
    FIntRect Rect, FIntRect ROI, int32 RasterStep, float Taper, float Pen, float Width, uint32 Sources)
{
    if (!View.ViewState || View.bStatePrevViewInfoIsReadOnly || View.bIsSceneCapture || GIsHighResScreenshot) { return Ink; }
    const uint32 Frame = View.Family->FrameNumber;
    for (auto It = StrokeInkHistories.CreateIterator(); It; ++It)
    {
        if (Frame - It.Value().Frame > 2u) { It.RemoveCurrent(); }
    }
    FStrokeInkHistory* Prev = StrokeInkHistories.Find(View.GetViewKey());
    bool Valid = Prev && Prev->Frame + 1 == Frame && Prev->ViewRect == Rect && Prev->RasterStep == RasterStep
        && Prev->Sources == Sources && Prev->Width == Width && Prev->Pen == Pen && Prev->Taper == Taper && !View.bCameraCut && !View.bPrevTransformsReset;
    auto* P = G.AllocParameters<FStrokeStableInkPS::FParameters>();
    P->View = View.ViewUniformBuffer;
    P->CurrentInk = Ink;
    P->PreviousInk = Valid ? G.RegisterExternalTexture(Prev->Texture) : Ink;
    P->Depth = View.GetSceneTextures().Depth.Resolve;
    P->roiMin = ROI.Min;
    P->viewMin = Rect.Min;
    P->viewSize = Rect.Size();
    P->previousMin = Valid ? Prev->ROI.Min : ROI.Min;
    P->previousSize = Valid ? Prev->ROI.Size() : ROI.Size();
    P->historyValid = Valid;
    auto* Out = G.CreateTexture(Ink->Desc, TEXT("Stroke.StableInk"));
    P->RenderTargets[0] = FRenderTargetBinding(Out, ERenderTargetLoadAction::ENoAction);
    FScreenPassTextureViewport VP(ROI.Size());
    TShaderMapRef<FStrokeStableInkPS> PS(View.ShaderMap);
    AddDrawScreenPass(G, RDG_EVENT_NAME("StrokeGen StableInk"), View, VP, VP, PS, P);
    StrokeInkHistories.Add(View.GetViewKey(), {G.ConvertToExternalTexture(Out), ROI, Rect, Frame, RasterStep, Taper, Pen, Width, Sources});
    return Out;
}

class FStrokeLayerEdgesPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FStrokeLayerEdgesPS);
    SHADER_USE_PARAMETER_STRUCT(FStrokeLayerEdgesPS,FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER(uint32, sources)
        SHADER_PARAMETER(uint32, rasterStep)
        SHADER_PARAMETER(FIntPoint, roiMin)
        SHADER_PARAMETER(FIntPoint, roiSize)
        SHADER_PARAMETER(FVector2f, projectionJitter)
        SHADER_PARAMETER(float, exposure)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TargetSurface)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Features)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Layers)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TextureGuide)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BaseColor)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FillColor)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneDepth)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Geometry)
        SHADER_PARAMETER(uint32, combineDirections)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FStrokeLayerEdgesPS,"/Engine/Private/DeferredToonStroke/LayerEdges.usf","MainPS",SF_Pixel);

class FStrokePreviewPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FStrokePreviewPS);
    SHADER_USE_PARAMETER_STRUCT(FStrokePreviewPS,FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER(uint32,rasterStep)
        SHADER_PARAMETER(FIntPoint,roiMin)
        SHADER_PARAMETER(FIntPoint,roiSize)
        SHADER_PARAMETER(uint32,preview)
        SHADER_PARAMETER(float,exposure)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D,Ink)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D,Source)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FStrokePreviewPS,"/Engine/Private/DeferredToonStroke/Preview.usf","MainPS",SF_Pixel);
}

uint32 GetDeferredToonStrokeSources(const FViewInfo& View)
{
    const int32 Mode = CVarToonStrokePreview.GetValueOnRenderThread();
    if (Mode < 1 || Mode > 4 || !StrokeMesh || View.Family->Scene != StrokeScene ||
        View.GetFeatureLevel() < ERHIFeatureLevel::SM6 || !IsPCPlatform(View.GetShaderPlatform())) { return 0; }
    return uint32(CVarToonStrokeSources.GetValueOnRenderThread()) & 255u;
}

FScreenPassTextureSlice DrawDeferredToonStrokePreview(FRDGBuilder& G,const FViewInfo& View,const FScreenPassTextureSlice& Input, FRDGTextureRef Features, FRDGTextureRef Layers, FRDGTextureRef TextureGuide)
{
    const int32 Mode=CVarToonStrokePreview.GetValueOnRenderThread();
    if ((Mode < 3 || Mode > 4) && !StrokeInkHistories.IsEmpty()) { StrokeInkHistories.Remove(View.GetViewKey()); }
    if (Mode<1 || Mode>4 || View.GetFeatureLevel()<ERHIFeatureLevel::SM6 || !IsPCPlatform(View.GetShaderPlatform())) { return Input; }
    if (View.Family->Scene!=StrokeScene || !StrokeMesh) { return Input; }
    const uint32 Sources=GetDeferredToonStrokeSources(View);
    const auto& Mesh=*StrokeMesh;
    const FMatrix Matrix=StrokeTransform.ToMatrixWithScale() * View.ViewMatrices.GetViewMatrix() * View.ViewMatrices.ComputeProjectionNoAAMatrix();
    FVector2D Lo(UE_BIG_NUMBER), Hi(-UE_BIG_NUMBER);
    const auto Rect=Input.ViewRect;
    uint32 FrontCorners = 0;
    for (uint32 I=0; I<8; ++I)
    {
        const FVector Corner((I&1)?Mesh.Bounds.Max.X:Mesh.Bounds.Min.X,(I&2)?Mesh.Bounds.Max.Y:Mesh.Bounds.Min.Y,
            (I&4)?Mesh.Bounds.Max.Z:Mesh.Bounds.Min.Z);
        const FVector4 C=Matrix.TransformFVector4(FVector4(Corner,1));
        if (C.W <= 0 || C.Z > C.W) { continue; }
        ++FrontCorners;
        const FVector2D P = FVector2D(Rect.Min) + FVector2D((C.X/C.W+1)*0.5*Rect.Width(),(1-C.Y/C.W)*0.5*Rect.Height());
        Lo=Lo.ComponentMin(P); Hi=Hi.ComponentMax(P);
    }
    if (!FrontCorners) { return Input; }
    FIntRect ROI = Rect;
    if (FrontCorners == 8)
    {
        if (Hi.X < Rect.Min.X || Hi.Y < Rect.Min.Y || Lo.X >= Rect.Max.X || Lo.Y >= Rect.Max.Y) { return Input; }
        Lo = Lo.ComponentMax(FVector2D(Rect.Min));
        Hi = Hi.ComponentMin(FVector2D(Rect.Max));
        ROI = FIntRect(FMath::FloorToInt(Lo.X)-4,FMath::FloorToInt(Lo.Y)-4,FMath::CeilToInt(Hi.X)+5,FMath::CeilToInt(Hi.Y)+5);
        ROI.Clip(Rect);
    }
    // Keep the list buffers bounded at close range. All visibility tests still read full-resolution scene depth.
    int32 RasterStep = 1;
    FIntPoint Extent = ROI.Size();
    while (int64(Extent.X) * Extent.Y > 192*1024)
    {
        ++RasterStep;
        ROI.Min.X = Rect.Min.X + ((ROI.Min.X-Rect.Min.X)/RasterStep)*RasterStep;
        ROI.Min.Y = Rect.Min.Y + ((ROI.Min.Y-Rect.Min.Y)/RasterStep)*RasterStep;
        Extent = FIntPoint::DivideAndRoundUp(ROI.Size(), RasterStep);
    }
    const uint32 Cap=4*Extent.X*Extent.Y, Edges=Mesh.Edges.Num();
    RDG_EVENT_SCOPE(G,"StrokeGen");
    auto Buffer=[&](uint32 Bytes,uint32 Count,const TCHAR* Label)
    { return G.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(Bytes,Count),Label); };
    auto Args=[&](FRDGBufferRef Count,uint32 Last,uint32 Multiplier)
    {
        auto* P=G.AllocParameters<FStrokeArgsCS::FParameters>();
        auto* Out=G.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndirectParameters>(),TEXT("Stroke.DrawArgs"));
        P->CountSource=G.CreateSRV(Count); P->DrawArgs=G.CreateUAV(Out,PF_R32_UINT); P->last=Last; P->multiplier=Multiplier;
        TShaderMapRef<FStrokeArgsCS> Shader(View.ShaderMap);
        FComputeShaderUtils::AddPass(G,RDG_EVENT_NAME("StrokeGen DrawArgs"),Shader,P,FIntVector(1,1,1));
        return Out;
    };
    auto Texture=[&](const TCHAR* Label, FIntPoint TextureExtent)
    { return G.CreateTexture(FRDGTextureDesc::Create2D(TextureExtent,PF_FloatRGBA,FClearValueBinding::Transparent,
        TexCreate_ShaderResource|TexCreate_RenderTargetable),Label); };
    FComputeParams State{};
    State.size=FUintVector2(Extent.X,Extent.Y); State.capacity=Cap; State.edgeCount=Edges;
    State.rasterStep=RasterStep; State.roiMin=ROI.Min; State.viewMin=Rect.Min; State.viewSize=Rect.Size(); State.localToClip=FMatrix44f(Matrix);
    State.eye=FVector3f(StrokeTransform.InverseTransformPosition(View.ViewMatrices.GetViewOrigin()));
    State.reverseWinding=1; // Local positions use UE winding; object-space camera accounts for instance transform.
    State.vertices=G.CreateSRV(CreateStructuredBuffer(G,TEXT("Stroke.Vertices"),MakeArrayView(Mesh.Vertices)));
#define RUN_STAGE(Name,N) { auto* Parameters=G.AllocParameters<FComputeParams>(); *Parameters=State; \
    TShaderMapRef<FStroke##Name> Shader(View.ShaderMap); \
    FComputeShaderUtils::AddPass(G,RDG_EVENT_NAME("StrokeGen " #Name),Shader,Parameters,FIntVector(FMath::DivideAndRoundUp(uint32(N),64u),1,1)); }
    const auto Scene=FScreenPassTexture::CopyFromSlice(G,Input);
    auto* Pixels=Texture(TEXT("Stroke.Contour"), Extent);
    const bool bGeometry = (Sources & 1u) && Edges > 0;
    if (bGeometry)
    {
        State.edges=G.CreateSRV(CreateStructuredBuffer(G,TEXT("Stroke.Edges"),MakeArrayView(Mesh.Edges)));
        auto* Projected=Buffer(16,Edges*2,TEXT("Stroke.Projected"));
        auto* Counts=Buffer(4,Edges,TEXT("Stroke.Counts"));
        auto* Scratch=Buffer(4,Edges,TEXT("Stroke.CountScratch"));
        State.projected=G.CreateUAV(Projected); State.counts=G.CreateUAV(Counts);
        RUN_STAGE(Extract,Edges);
        for (uint32 S=1; S<Edges; S*=2)
        {
            State.stride=S; State.scanIn=G.CreateSRV(Counts); State.scanOut=G.CreateUAV(Scratch);
            RUN_STAGE(ScanCounts,Edges); Swap(Counts,Scratch);
        }
        auto* Z=G.CreateTexture(FRDGTextureDesc::Create2D(Extent,PF_DepthStencil,FClearValueBinding::DepthFar,
            TexCreate_DepthStencilTargetable),TEXT("Stroke.HardDepth"));
        auto* Raster=G.AllocParameters<FStrokeDrawParameters>();
        Raster->projectionJitter = FVector2f(View.TemporalJitterPixels);
        Raster->rasterStep=RasterStep; Raster->size=State.size; Raster->viewMin=Rect.Min; Raster->viewSize=Rect.Size(); Raster->roiMin=ROI.Min; Raster->edgeCount=Edges;
        Raster->sceneDepth=View.GetSceneTextures().Depth.Resolve; Raster->DrawOffsets=G.CreateSRV(Counts);
        Raster->DrawProjected=G.CreateSRV(Projected); Raster->IndirectArgs=Args(Counts,Edges-1,1);
        Raster->RenderTargets[0]=FRenderTargetBinding(Pixels,ERenderTargetLoadAction::EClear);
        Raster->RenderTargets.DepthStencil=FDepthStencilBinding(Z,ERenderTargetLoadAction::EClear,ERenderTargetLoadAction::ENoAction,FExclusiveDepthStencil::DepthWrite_StencilNop);
        DrawStrips<FStrokePixelVS,FStrokePixelPS>(G,View,Raster,Extent,true);
    }
    else { AddClearRenderTargetPass(G, Pixels, FLinearColor::Transparent); }

    FRDGTextureRef LayerPixels = nullptr;
    if ((Sources & ~1u) && Features && !Mesh.SurfaceIndices.IsEmpty())
    {
        auto* Surface = G.CreateTexture(FRDGTextureDesc::Create2D(ROI.Size(), PF_R8, FClearValueBinding::Black,
            TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("Stroke.VisibleTargetSurface"));
        auto* S = G.AllocParameters<FStrokeDrawParameters>();
        S->surfaceToClip = FMatrix44f(StrokeTransform.ToMatrixWithScale()*View.ViewMatrices.GetViewProjectionMatrix());
        S->surfaceVertices = State.vertices;
        S->surfaceIndices = G.CreateSRV(CreateStructuredBuffer(G,TEXT("Stroke.SurfaceIndices"),MakeArrayView(Mesh.SurfaceIndices)));
        S->roiMin=ROI.Min; S->inkSize=ROI.Size(); S->viewMin=Rect.Min; S->viewSize=Rect.Size();
        S->sceneDepth=View.GetSceneTextures().Depth.Resolve;
        S->RenderTargets[0]=FRenderTargetBinding(Surface, ERenderTargetLoadAction::EClear);
        DrawStrips<FStrokeSurfaceVS,FStrokeSurfacePS>(G,View,S,ROI.Size(),false,Mesh.SurfaceIndices.Num()/3);

        LayerPixels = Texture(TEXT("Stroke.LayerContours"), Extent);
        auto* L = G.AllocParameters<FStrokeLayerEdgesPS::FParameters>();
        L->sources=Sources; L->rasterStep=RasterStep; L->roiMin=ROI.Min; L->roiSize=ROI.Size();
        L->projectionJitter=FVector2f(View.TemporalJitterPixels); L->exposure=View.PreExposure;
        L->TargetSurface=Surface; L->Features=Features; L->Layers=Layers ? Layers : Features;
        L->TextureGuide=TextureGuide ? TextureGuide : Features;
        L->BaseColor=View.GetSceneTextures().GBufferC ? View.GetSceneTextures().GBufferC : Features;
        L->FillColor=Scene.Texture; L->SceneDepth=S->sceneDepth; L->Geometry=Pixels; L->combineDirections=Mode==1 && bGeometry;
        L->RenderTargets[0]=FRenderTargetBinding(LayerPixels,ERenderTargetLoadAction::ENoAction);
        const FScreenPassTextureViewport Grid(Extent);
        TShaderMapRef<FStrokeLayerEdgesPS> PS(View.ShaderMap);
        AddDrawScreenPass(G,RDG_EVENT_NAME("StrokeGen LayerEdges"),View,Grid,Grid,PS,L);
    }
    FRDGTextureRef Ink=LayerPixels ? LayerPixels : Pixels;
    if (Mode>1)
    {
        Ink=Texture(TEXT("Stroke.Brush"), ROI.Size());
        AddClearRenderTargetPass(G,Ink,FLinearColor::Transparent);
        const float Width=FMath::Clamp(CVarToonStrokeWidth.GetValueOnRenderThread(),0.f,4.f);
        const float Pen=FMath::Clamp(CVarToonStrokePen.GetValueOnRenderThread(),0.f,1.f);
        const float Taper=FMath::Max(0.f,CVarToonStrokeTaper.GetValueOnRenderThread())/RasterStep;
        auto DrawBrush = [&](FRDGTextureRef Contours)
        {
            auto* Total=Buffer(4,1,TEXT("Stroke.Total"));
            auto* Rejected=Buffer(4,Cap,TEXT("Stroke.Rejected"));
            auto* Rings=Buffer(16,Cap,TEXT("Stroke.Rings"));
            auto* Keep=Buffer(4,Cap,TEXT("Stroke.Keep"));
            auto* Tangents=Buffer(8,Cap,TEXT("Stroke.Tangents"));
            auto* A=Buffer(8,Cap,TEXT("Stroke.ListA")); auto* B=Buffer(8,Cap,TEXT("Stroke.ListB"));
            State.nextEdge=G.CreateUAV(Buffer(4,Cap,TEXT("Stroke.Next"))); State.prevEdge=G.CreateUAV(Buffer(4,Cap,TEXT("Stroke.Previous")));
            State.heads=G.CreateUAV(Buffer(4,Cap,TEXT("Stroke.Heads"))); State.bases=G.CreateUAV(Buffer(4,Cap,TEXT("Stroke.Bases")));
            State.total=G.CreateUAV(Total); State.rejected=G.CreateUAV(Rejected);
            AddClearUAVPass(G,State.total,0u); AddClearUAVPass(G,State.rejected,0u);
            State.contour=Contours; State.listOut=G.CreateUAV(A); RUN_STAGE(Link,Cap);
            auto ListPair=[&] { State.listIn=G.CreateSRV(A); State.listOut=G.CreateUAV(B); Swap(A,B); };
            for(uint32 S=1;S<Cap;S*=2) { ListPair(); RUN_STAGE(FindHead,Cap); }
            ListPair(); RUN_STAGE(StartRank,Cap);
            for(uint32 S=1;S<Cap;S*=2) { ListPair(); RUN_STAGE(Rank,Cap); }
            State.listIn=G.CreateSRV(A); RUN_STAGE(Allocate,Cap);
            auto* Pos=Buffer(8,Cap,TEXT("Stroke.Position")); auto* Temp=Buffer(8,Cap,TEXT("Stroke.Smooth"));
            State.rings=G.CreateUAV(Rings); State.positions=G.CreateUAV(Pos); RUN_STAGE(Serialize,Cap);
            for(int32 I=0;I<2;++I) { State.inputPos=G.CreateSRV(Pos); State.positions=G.CreateUAV(Temp); RUN_STAGE(Smooth,Cap); Swap(Pos,Temp); }
            State.inputPos=G.CreateSRV(Pos); State.tangents=G.CreateUAV(Tangents); State.keep=G.CreateUAV(Keep);
            RUN_STAGE(FitAndVote,Cap); RUN_STAGE(CountRejected,Cap);
            auto* Arc=Buffer(16,Cap,TEXT("Stroke.Arc")); auto* ArcTemp=Buffer(16,Cap,TEXT("Stroke.ArcScratch"));
            State.arcOut=G.CreateUAV(Arc); RUN_STAGE(StartArc,Cap);
            for(uint32 S=1;S<Cap;S*=2)
            {
                State.arcIn=G.CreateSRV(Arc); State.arcOut=G.CreateUAV(ArcTemp); RUN_STAGE(ScanArc,Cap); Swap(Arc,ArcTemp);
            }
            auto* Brush=G.AllocParameters<FStrokeDrawParameters>();
            Brush->size=State.size; Brush->DrawTotal=G.CreateSRV(Total); Brush->DrawRings=G.CreateSRV(Rings);
            Brush->DrawKeep=G.CreateSRV(Keep); Brush->DrawRejected=G.CreateSRV(Rejected); Brush->DrawTangents=G.CreateSRV(Tangents);
            Brush->inkSize = ROI.Size();
            Brush->rasterStep = RasterStep;
            Brush->projectionJitter = FVector2f(View.TemporalJitterPixels);
            Brush->pen = Pen;
            Brush->contour = Contours;
            Brush->inputPos=G.CreateSRV(Pos); Brush->arcIn=G.CreateSRV(Arc);
            Brush->fullWidth = Width;
            Brush->taper=Taper; Brush->IndirectArgs=Args(Total,0,6);
            Brush->RenderTargets[0]=FRenderTargetBinding(Ink,ERenderTargetLoadAction::ELoad);
            DrawStrips<FStrokeBrushVS,FStrokeBrushPS>(G,View,Brush,ROI.Size(),false);
        };
        if (bGeometry) { DrawBrush(Pixels); }
        if (LayerPixels) { DrawBrush(LayerPixels); }
        if (Mode >= 3)
        {
            Ink = StabilizeStrokeInk(G, View, Ink, Rect, ROI, RasterStep, Taper, Pen, Width, Sources);
        }
    }
#undef RUN_STAGE
    const auto Out=FScreenPassRenderTarget::CreateFromInput(G,Scene,View.GetOverwriteLoadAction(),TEXT("Stroke.Preview"));
    auto* P=G.AllocParameters<FStrokePreviewPS::FParameters>();
    P->Ink=Ink; P->Source=Scene.Texture; P->roiMin=ROI.Min; P->roiSize=ROI.Size(); P->rasterStep=RasterStep; P->preview=Mode; P->exposure=View.PreExposure;
    P->RenderTargets[0]=Out.GetRenderTargetBinding();
    TShaderMapRef<FStrokePreviewPS> PS(View.ShaderMap);
    const FScreenPassTextureViewport VP(Scene);
    AddDrawScreenPass(G,RDG_EVENT_NAME("StrokeGen Preview"),View,VP,VP,PS,P);
    return FScreenPassTextureSlice::CreateFromScreenPassTexture(G,FScreenPassTexture(Out));
}
