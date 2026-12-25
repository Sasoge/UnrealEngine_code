// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/DeferredToonVolumeComponent.h"
#include "Engine/DeferredToonShadingProfile.h"
#include "Engine/DeferredToonVolume.h"
#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Misc/AutomationTest.h"
#include "PropertyEditorModule.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeferredToonAODetailsTest, "Editor.DeferredToon.AODetails",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeferredToonAODetailsTest::RunTest(const FString& Parameters)
{
    auto& Editor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
    // Exercise both the selected actor and its component without touching the open world.
    auto* Volume = NewObject<ADeferredToonVolume>();
    auto* Local = Volume->GetComponent();
    auto* Profile = NewObject<UDeferredToonShadingProfile>();
    const auto SetStyle = [](auto* Style)
    {
        Style->OutputMode = EDeferredToonVolumeOutputMode::DirectLightGrade;
        Style->ScreenSpaceAOMode = EDeferredToonScreenSpaceAOMode::StableBinary;
        Style->MaterialOcclusionMode = EDeferredToonMaterialOcclusionMode::HardTwoTone;
        Style->IndirectOcclusionMode = EDeferredToonIndirectOcclusionMode::Native;
    };
    SetStyle(Local);
    SetStyle(Profile);

    const auto Inspect = [&](const TArray<UObject*>& Objects, bool bFilter, const TArray<FName>& ExpectedFields, bool bShared = false, bool bToggle = false)
    {
        auto Rows = Editor.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
        Rows->SetObjects(Objects);
        if (bFilter) { Rows->FilterNodes({TEXT("AO")}); }
        TArray<TSharedRef<IDetailTreeNode>> Groups;
        int32 Categories = 0;
        for (const auto& Category : Rows->GetRootTreeNodes())
        {
            const FName Name = Category->GetNodeName();
            TestFalse(TEXT("No duplicate source categories"), Name == TEXT("Toon Material AO")
                || Name == TEXT("Toon Screen Space AO") || Name == TEXT("Toon Occlusion"));
            if (Name == TEXT("Toon AO"))
            {
                ++Categories;
                Category->GetChildren(Groups);
            }
        }
        TestEqual(TEXT("One AO category"), Categories, 1);
        TArray<FName> Sources;
        TArray<FName> Fields;
        for (const auto& Group : Groups)
        {
            if (Group->GetNodeName().IsNone()) { continue; }
            Sources.Add(Group->GetNodeName());
            TArray<TSharedRef<IDetailTreeNode>> Children;
            Group->GetChildren(Children);
            for (const auto& Child : Children)
            {
                Fields.Add(Child->GetNodeName());
                if (bToggle && Child->GetNodeName() == TEXT("OutlineRealtimeAOStrength"))
                {
                    FDetailWidgetRow Widgets;
                    TSharedPtr<SWidget> Label, Slider;
                    Child->GetRow()->GetDefaultWidgets(Label, Slider, Widgets);
                    TestTrue(TEXT("AO source checkbox is bound"), Widgets.OnEditConditionValueChanged.IsBound());
                    TestFalse(TEXT("Not all profiles request AO"), Widgets.EditConditionValue.Get(true));
                    Widgets.OnEditConditionValueChanged.ExecuteIfBound(true);
                    TestTrue(TEXT("All profiles request AO"), Widgets.EditConditionValue.Get(false));
                    Widgets.OnEditConditionValueChanged.ExecuteIfBound(false);
                    TestFalse(TEXT("AO source cleared"), Widgets.EditConditionValue.Get(true));
                }
            }
        }
        if (bShared)
        {
            TestTrue(TEXT("Link or mixed-selection guidance is visible"), !Groups.IsEmpty());
            TestTrue(TEXT("Shared volumes hide inactive local controls"), Sources.IsEmpty());
            return;
        }
        const TArray<FName> Expected{TEXT("ToonScreenSpaceAO"), TEXT("ToonMaterialAO"), TEXT("ToonSkyAO")};
        TestEqual(TEXT("Number of searchable AO source rows"), Sources.Num(), Expected.Num());
        TestTrue(TEXT("Real-time, material, then SkyLight mode rows"), Sources == Expected);
        TestTrue(TEXT("Only the active AO controls appear, in the expected order"), Fields == ExpectedFields);
    };
    const TArray<FName> BinaryFields{TEXT("ScreenSpaceAOThreshold"), TEXT("ScreenSpaceAOStrength"),
        TEXT("ScreenSpaceAOColorWeight"),
        TEXT("MaterialOcclusionThreshold"), TEXT("MaterialOcclusionStrength")};
    Inspect({Volume}, true, BinaryFields);
    Inspect({Local}, false, BinaryFields);
    Inspect({Local}, true, BinaryFields);
    Inspect({Profile}, true, BinaryFields);
    auto PaletteFields = BinaryFields;
    PaletteFields.Insert(FName(TEXT("ScreenSpaceAODeepColor")), 3);
    Local->ScreenSpaceAOColorWeight = 1.0f;
    Inspect({Volume}, true, PaletteFields);
    Profile->CopyFromVolume(Local);
    Inspect({Profile}, true, PaletteFields);
    Local->bEnableOutline = true;
    Local->ScreenSpaceAOMode = EDeferredToonScreenSpaceAOMode::DualScale;
    auto InkFields = PaletteFields;
    InkFields.Insert(FName(TEXT("OutlineRealtimeAOStrength")), 4);
    Inspect({Volume}, true, InkFields); // Checkbox accessible even before selecting this source.
    Local->AdditionalOutlineSources = int32(EDeferredToonOutlineSource::RealtimeAO) | int32(EDeferredToonOutlineSource::MaterialAO);
    Local->OutlineRealtimeAOStrength = 0.6f;
    Profile->CopyFromVolume(Local);
    TestEqual(TEXT("AO source flags copied"), Profile->AdditionalOutlineSources, Local->AdditionalOutlineSources);
    TestTrue(TEXT("Dual-scale AO copied"), Profile->ScreenSpaceAOMode == EDeferredToonScreenSpaceAOMode::DualScale);
    TestEqual(TEXT("AO ink copied"), Profile->OutlineRealtimeAOStrength, 0.6f);
    Inspect({Profile}, true, InkFields);
    Inspect({Local}, false, InkFields);
    auto* Other = NewObject<UDeferredToonShadingProfile>();
    Other->CopyFromVolume(Local);
    Other->AdditionalOutlineSources = int32(EDeferredToonOutlineSource::Highlight);
    Inspect({Profile, Other}, true, InkFields, false, true);
    TestEqual(TEXT("Keep material AO"), Profile->AdditionalOutlineSources, int32(EDeferredToonOutlineSource::MaterialAO));
    TestEqual(TEXT("Keep highlight"), Other->AdditionalOutlineSources, int32(EDeferredToonOutlineSource::Highlight));
    Local->bEnableOutline = false;
    Local->ScreenSpaceAOMode = EDeferredToonScreenSpaceAOMode::Disabled;
    Local->MaterialOcclusionMode = EDeferredToonMaterialOcclusionMode::Grayscale;
    Local->IndirectOcclusionMode = EDeferredToonIndirectOcclusionMode::HardTwoTone;
    Inspect({Local}, true, {TEXT("MaterialOcclusionStrength"), TEXT("IndirectOcclusionThreshold"),
        TEXT("IndirectOcclusionStrength")});
    Local->MaterialOcclusionMode = EDeferredToonMaterialOcclusionMode::Disabled;
    Local->IndirectOcclusionMode = EDeferredToonIndirectOcclusionMode::Native;
    Inspect({Local}, true, {});
    auto* Linked = NewObject<UDeferredToonVolumeComponent>();
    Linked->SharedShadingProfile = Profile;
    Inspect({Linked}, true, {}, true);
    Inspect({Local, Linked}, true, {}, true);
    Local->SharedShadingProfile = Profile;
    Inspect({Volume}, true, {}, true);
    Inspect({Local, Linked}, true, {}, true);
    return true;
}
#endif
