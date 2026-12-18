#include "ToonVSMReceiver.h"
#include "Engine/World.h"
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

void SetupToonVSMReceivers(FToonVSMReceiverParameters& Out, const FViewInfo& View, bool bOpaque)
{
    using namespace ToonVSMReceiver;
    Out.ToonVSMRowCount = 0;
    Out.ToonVSMMode = 0;
    const int32 Setting = Mode.GetValueOnRenderThread();
    if (Setting < 1 || Setting > 3 || !bOpaque || Rows.IsEmpty() || !View.IsPerspectiveProjection()
        || !View.Family || View.Family->Scene != OwnerScene || !Owner.IsValid(true, true))
    {
        return;
    }
    Out.ToonVSMMode = uint32(Setting);
    for (const FRow& Row : Rows)
    {
        const int32 Start = 4 * Out.ToonVSMRowCount++;
        const FVector3f Center(Row.Center + View.ViewMatrices.GetPreViewTranslation());
        Out.ToonVSMRows[Start] = FVector4f(Center, float(Row.Count));
        Out.ToonVSMRows[Start + 1] = FVector4f(FVector3f(Row.Rotation.GetAxisX()), Row.HalfSize.X);
        Out.ToonVSMRows[Start + 2] = FVector4f(FVector3f(Row.Rotation.GetAxisY()), Row.HalfSize.Y);
        Out.ToonVSMRows[Start + 3] = FVector4f(FVector3f(Row.Rotation.GetAxisZ()) * Row.Spacing, Row.HalfSize.Z);
    }
}
