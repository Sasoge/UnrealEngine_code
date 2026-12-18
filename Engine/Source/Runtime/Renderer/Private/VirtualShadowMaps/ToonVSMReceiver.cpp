#include "ToonVSMReceiver.h"
#include "Engine/World.h"
#include "ToonStructureLighting.h"
#include "RenderGraphUtils.h"
#include "SystemTextures.h"
#include "HAL/IConsoleManager.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"

DEFINE_LOG_CATEGORY_STATIC(LogToonVSMReceiver, Log, All);

namespace ToonVSMReceiver
{
    // Development fixture for a few rows of static oriented bars. No asset changes,
    // no scene coordinates in the shader. The render thread owns the snapshot.
    struct FRow
    {
        FVector Center;
        FQuat Rotation;
        FVector3f HalfSize;
        float Spacing;
        int32 Count;
    };

    static TWeakObjectPtr<UWorld> Owner;
    static const FSceneInterface* OwnerScene = nullptr;
    static TArray<FRow> Rows;
    static TAutoConsoleVariable<int32> Mode(TEXT("r.Toon.Structure.VSM"), 0,
        TEXT("0: native, 1: keep native and visible proxy faces, 2: disable backface culling on proxies, 3: representative faces and light-facing sample."),
        ECVF_RenderThreadSafe);

    static TAutoConsoleVariable<int32> Shading(TEXT("r.Toon.Structure.Shading"), 0,
        TEXT("0 native, 1 grade visible bar faces, 2 show structure IDs, 3 show face response and blend."), ECVF_RenderThreadSafe);
    static TAutoConsoleVariable<float> FullPixels(TEXT("r.Toon.Structure.FullPixels"), 2.f,
        TEXT("Full representative diffuse below this projected width in render pixels."), ECVF_RenderThreadSafe);
    static TAutoConsoleVariable<float> FadePixels(TEXT("r.Toon.Structure.FadePixels"), 5.f,
        TEXT("Return to surface diffuse at this projected width in render pixels."), ECVF_RenderThreadSafe);

    static void Configure(const TArray<FString>& Args, UWorld* World)
    {
        if (!World || !World->Scene)
        {
            return;
        }
        const bool bClear = Args.Num() == 1 && Args[0].Equals(TEXT("clear"), ESearchCase::IgnoreCase);
        FRow Row{};
        if (!bClear)
        {
            double V[11]{};
            bool bValid = Args.Num() == UE_ARRAY_COUNT(V);
            for (int32 Index = 0; bValid && Index < Args.Num(); ++Index)
            {
                bValid = Args[Index].IsNumeric() && LexTryParseString(V[Index], *Args[Index])
                    && FMath::IsFinite(V[Index]) && FMath::Abs(V[Index]) <= 1.e9;
            }
            if (!bValid || V[6] <= 0 || V[7] <= 0 || V[8] <= 0 || V[9] < 1 || V[9] > 4096
                || V[9] != FMath::FloorToDouble(V[9]) || (V[9] > 1 && V[10] <= 2 * V[6]))
            {
                UE_LOG(LogToonVSMReceiver, Warning, TEXT("Expected first center XYZ, pitch yaw roll, half extents UVAxis, count, spacing along U (cm)."));
                return;
            }
            Row.Center = FVector(V[0], V[1], V[2]);
            Row.Rotation = FRotator(V[3], V[4], V[5]).Quaternion();
            Row.HalfSize = FVector3f(float(V[6]), float(V[7]), float(V[8]));
            Row.Count = int32(V[9]);
            Row.Spacing = Row.Count > 1 ? float(V[10]) : 1.0f;
        }
        ENQUEUE_RENDER_COMMAND(ConfigureToonVSMRow)(
            [WeakWorld = TWeakObjectPtr<UWorld>(World), Target = World->Scene, Row, bClear](FRHICommandListImmediate&)
            {
                if (Owner != WeakWorld || OwnerScene != Target || bClear)
                {
                    Rows.Reset();
                    Owner = WeakWorld;
                    OwnerScene = Target;
                }
                if (!bClear)
                {
                    if (Rows.Num() >= TOON_VSM_MAX_ROWS)
                    {
                        UE_LOG(LogToonVSMReceiver, Warning, TEXT("Toon VSM row limit reached. Clear before reloading."));
                        return;
                    }
                    Rows.Add(Row);
                }
                UE_LOG(LogToonVSMReceiver, Display, TEXT("Toon VSM rows: %d"), Rows.Num());
            });
    }

    static FAutoConsoleCommandWithWorldAndArgs RowCommand(TEXT("r.Toon.Structure.VSM.Row"),
        TEXT("clear, or append: X Y Z Pitch Yaw Roll HalfU HalfV HalfAxis Count SpacingU. One test world at a time."),
        FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Configure), ECVF_Cheat);
}

const FToonStructureView* FindToonStructureView(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
    const auto* Frame = GraphBuilder.Blackboard.Get<FToonStructureFrame>();
    return Frame ? Frame->Views.Find(&View) : nullptr;
}

static FToonStructureView* GetOrUploadStructure(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
    using namespace ToonVSMReceiver;
    if (Rows.IsEmpty() || !View.IsPerspectiveProjection() || !View.Family
        || View.Family->Scene != OwnerScene || !Owner.IsValid(true, true))
    {
        return nullptr;
    }

    // One upload per view, shared across page marking, all projections and box batches.
    auto& Views = GraphBuilder.Blackboard.GetOrCreate<FToonStructureFrame>().Views;
    if (auto* Existing = Views.Find(&View))
    {
        return Existing;
    }
    TArray<FVector4f, TInlineAllocator<TOON_VSM_MAX_ROWS * 4>> Data;
    for (const FRow& Row : Rows)
    {
        const FVector3f Center(Row.Center + View.ViewMatrices.GetPreViewTranslation());
        Data.Add(FVector4f(Center, float(Row.Count)));
        Data.Add(FVector4f(FVector3f(Row.Rotation.GetAxisX()), Row.HalfSize.X));
        Data.Add(FVector4f(FVector3f(Row.Rotation.GetAxisY()), Row.HalfSize.Y));
        Data.Add(FVector4f(FVector3f(Row.Rotation.GetAxisZ()) * Row.Spacing, Row.HalfSize.Z));
    }
    FToonStructureView& Entry = Views.Add(&View);
    auto& Out = Entry.Receivers;
    Out.ToonVSMRowCount = Rows.Num();
    Out.ToonVSMMode = uint32(Mode.GetValueOnRenderThread());
    Out.ToonStructureRows = GraphBuilder.CreateSRV(CreateStructuredBuffer(
        GraphBuilder, TEXT("DeferredToon.StructureRows"), MakeConstArrayView(Data)));
    Entry.Shading = uint32(FMath::Clamp(Shading.GetValueOnRenderThread(), 0, 3));
    Entry.WidthRange.X = FMath::Max(0.01f, FullPixels.GetValueOnRenderThread());
    Entry.WidthRange.Y = FMath::Max(Entry.WidthRange.X + 0.01f, FadePixels.GetValueOnRenderThread());
    return &Entry;
}

FToonStructureView* PrepareToonStructureLighting(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
    return ToonVSMReceiver::Shading.GetValueOnRenderThread() > 0 ? GetOrUploadStructure(GraphBuilder, View) : nullptr;
}

void SetupToonVSMReceivers(FRDGBuilder& GraphBuilder, FToonVSMReceiverParameters& Out, const FViewInfo& View, bool bOpaque)
{
    const int32 Mode = ToonVSMReceiver::Mode.GetValueOnRenderThread();
    if (bOpaque && Mode >= 1 && Mode <= 3)
    {
        if (const auto* Entry = GetOrUploadStructure(GraphBuilder, View))
        {
            Out = Entry->Receivers;
            return;
        }
    }
    Out.ToonVSMRowCount = 0;
    Out.ToonVSMMode = 0;
    Out.ToonStructureRows = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FVector4f)));
}
