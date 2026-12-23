#include "PostProcess/DeferredToonAOViewport.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeferredToonAOViewportTest, "Engine.DeferredToon.AOViewportCoverage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeferredToonAOViewportTest::RunTest(const FString& Parameters)
{
    using namespace DeferredToonAOViewport;
    const FIntRect View(100, 50, 1100, 650);
    const FBox Box(FVector(-.5, -.5, 0), FVector(.5, .5, 1));
    const FIntRect Projected = Project(Box, FMatrix::Identity, View);
    TestTrue(TEXT("Projection includes viewport origin and raster guard"), Projected == FIntRect(348, 198, 852, 502));
    TestTrue(TEXT("Offscreen box is empty"), Project(FBox(FVector(2,2,0), FVector(3,3,1)), FMatrix::Identity, View).Area() == 0);
    TestTrue(TEXT("Invalid bounds conservatively cover the view"), Project(FBox(ForceInit), FMatrix::Identity, View) == View);
    FMatrix Perspective = FMatrix::Identity;
    Perspective.M[2][3] = 1; Perspective.M[3][3] = 0;
    TestTrue(TEXT("Camera-plane crossing falls back"), Project(FBox(FVector(-1,-1,-1), FVector(1,1,1)), Perspective, View) == View);
    TestTrue(TEXT("Extreme projected coordinates safely clamp before integer conversion"),
        Project(FBox(FVector(-1e20,-1e20,1), FVector(1e20,1e20,2)), Perspective, View) == View);
    const FWorkRects R(Projected, View, 8);
    TestTrue(TEXT("Final valid coverage has a motion guard"), R.Valid == FIntRect(340,190,860,510));
    TestTrue(TEXT("Temporal output supports morphology"), R.Temporal == FIntRect(337,187,863,513));
    TestTrue(TEXT("Continuous AO supports temporal neighborhood clamp"), R.Spatial == FIntRect(336,186,864,514));
    TestTrue(TEXT("Horizontal output includes all vertical kernel taps"), R.Horizontal == FIntRect(336,178,864,522));
    TestTrue(TEXT("Seed always covers the entire view"), R.ForStage(0, FIntPoint::ZeroValue, View) == View);
    TestTrue(TEXT("Final history cannot advertise the incomplete work fringe"), R.ForStage(5, FIntPoint::ZeroValue, View) == R.Valid);
    TestTrue(TEXT("Contact history excludes the one-pixel classification halo"), R.ForStage(7, FIntPoint::ZeroValue, View) == R.Valid);
    TestTrue(TEXT("Contact grow taps cover the valid edge"), Expand(R.Valid, 1, 1, View) == FIntRect(339,189,861,511));
    const FWorkRects Full(View, View, 8);
    for (int32 Stage = 0; Stage < 8; ++Stage)
    {
        TestTrue(TEXT("Full coverage and diagnostics are unchanged"), Full.ForStage(Stage, FIntPoint(1,0), View) == View);
    }
    return true;
}
#endif
