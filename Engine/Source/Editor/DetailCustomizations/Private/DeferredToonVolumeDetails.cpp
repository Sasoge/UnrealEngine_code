#include "DeferredToonVolumeDetails.h"
#include "Engine/DeferredToonShadingProfile.h"
#include "Editor.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "Factories/DataAssetFactory.h"
#include "ScopedTransaction.h"
#include "IPropertyUtilities.h"
// [DeferredToon] Keep rendering/serialization independent from editor presentation.
#include "DeferredToonDetailsLanguage.h"
#include "Containers/Ticker.h"
#include "DetailWidgetRow.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "HAL/IConsoleManager.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include "Components/DeferredToonVolumeComponent.h"
#include "DetailCategoryBuilder.h"
#include "IDetailChildrenBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"

namespace
{
    void SetLanguageAndRefresh(bool bChinese)
    {
        DeferredToonDetailsLanguage::SetChinese(bChinese);
        // [DeferredToon] Rebuild all details views after the button event returns.
        // This refreshes native enum options and avoids destroying an active widget.
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
        {
            if (FPropertyEditorModule* Module = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
            {
                Module->NotifyCustomizationModuleChanged();
            }
            return false;
        }));
    }
}

TSharedRef<IDetailCustomization> FDeferredToonVolumeDetails::MakeInstance()
{
    DeferredToonDetailsLanguage::Apply(DeferredToonDetailsLanguage::IsChinese());
    return MakeShared<FDeferredToonVolumeDetails>();
}

void FDeferredToonVolumeDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
    const bool bChinese = DeferredToonDetailsLanguage::IsChinese();
    // [DeferredToon] This preference belongs to the editor user/project, not the volume.
    IDetailCategoryBuilder& Language = DetailBuilder.EditCategory(TEXT("Toon Language"), FText::FromString(TEXT("界面语言 / Language")));
    Language.SetSortOrder(-1);
    Language.AddCustomRow(FText::FromString(TEXT("中文 English Language 语言")))
    .WholeRowContent()
    [
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(0, 2, 8, 2)
        [
            SNew(SButton).Text(FText::FromString(TEXT("中文"))).IsEnabled(!bChinese)
            .ToolTipText(FText::FromString(TEXT("只切换风格化盒体面板，不修改场景或编辑器全局语言。")))
            .OnClicked_Lambda([]() { SetLanguageAndRefresh(true); return FReply::Handled(); })
        ]
        + SHorizontalBox::Slot().AutoWidth().Padding(0, 2, 0, 2)
        [
            SNew(SButton).Text(FText::FromString(TEXT("English"))).IsEnabled(bChinese)
            .ToolTipText(FText::FromString(TEXT("Change only the toon authoring UI; scene assets and global editor language stay unchanged.")))
            .OnClicked_Lambda([]() { SetLanguageAndRefresh(false); return FReply::Handled(); })
        ]
    ];
    // [DeferredToon] Order by authoring task, not by the order fields were added.
    struct FSection { const TCHAR* Name; FText Label; bool bCollapsed; };
    const FSection Sections[] = {
        {TEXT("Toon Shared Style"), FText::FromString(bChinese ? TEXT("风格化 | 共享风格") : TEXT("Toon | Shared Style")), false},
        {TEXT("Toon Output"), FText::FromString(bChinese ? TEXT("风格化 | 输出") : TEXT("Toon | Output")), false},
        {TEXT("Toon Distance LOD"), FText::FromString(bChinese ? TEXT("风格化 | 距离层级") : TEXT("Toon | Distance Tiers")), false},
        {TEXT("Toon Bands"), FText::FromString(bChinese ? TEXT("风格化 | 明暗分档") : TEXT("Toon | Light Bands")), false},
        {TEXT("Toon Material Response"), FText::FromString(bChinese ? TEXT("风格化 | 材质响应") : TEXT("Toon | Material Response")), false},
        {TEXT("Toon Palette"), FText::FromString(bChinese ? TEXT("风格化 | 配色") : TEXT("Toon | Colors")), false},
        {TEXT("Toon Outline"), FText::FromString(bChinese ? TEXT("风格化 | 描边") : TEXT("Toon | Outline")), true},
        {TEXT("Toon Specular"), FText::FromString(bChinese ? TEXT("风格化 | 直接光高光") : TEXT("Toon | Direct Specular")), true}, // [DeferredToon]
        {TEXT("Toon Emissive"), FText::FromString(bChinese ? TEXT("风格化 | 自发光") : TEXT("Toon | Emissive")), true},
        {TEXT("Toon Reflections"), FText::FromString(bChinese ? TEXT("风格化 | 环境镜面反射") : TEXT("Toon | Environment Reflections")), true},
        {TEXT("Toon Indirect"), FText::FromString(bChinese ? TEXT("风格化 | 间接漫反射") : TEXT("Toon | Indirect Diffuse")), true}, // [DeferredToon]
        {TEXT("Toon Screen Space AO"), FText::FromString(bChinese ? TEXT("风格化 | 实时 AO（SSAO）") : TEXT("Toon | Real-Time AO (SSAO)")), true},
        {TEXT("Toon Occlusion"), FText::FromString(bChinese ? TEXT("风格化 | 独立遮蔽（AO）") : TEXT("Toon | Independent Occlusion (AO)")), true}, // [DeferredToon]
        {TEXT("Toon Material AO"), FText::FromString(bChinese ? TEXT("风格化 | 材质遮蔽（AO）") : TEXT("Toon | Material Occlusion (AO)")), true},
        {TEXT("Toon Textures"), FText::FromString(bChinese ? TEXT("风格化 | 纹理") : TEXT("Toon | Textures")), true},
        {TEXT("Toon Bounds"), FText::FromString(bChinese ? TEXT("风格化 | 盒体范围与混合") : TEXT("Toon | Box & Blending")), true},
        {TEXT("Toon Debug"), FText::FromString(bChinese ? TEXT("风格化 | 调试") : TEXT("Toon | Debug")), true},
        {TEXT("Toon Advanced"), FText::FromString(bChinese ? TEXT("风格化 | 高级设置") : TEXT("Toon | Advanced")), true},
        {TEXT("Toon Style Lab"), FText::FromString(bChinese ? TEXT("风格化 | 实验分层") : TEXT("Toon | Experimental Layers")), true},
    };
    // A positive override also replaces the sliders. Keep this visible in
    // both the local component and the shared profile while comparing modes.
    DetailBuilder.EditCategory(TEXT("Toon Screen Space AO")).AddCustomRow(FText::FromString(TEXT("SSAO 实时 AO")))
    .Visibility(TAttribute<EVisibility>::CreateLambda([]()
    {
        const auto* Mode = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Toon.SSAO"));
        return Mode && Mode->GetInt() != 0 ? EVisibility::Visible : EVisibility::Collapsed;
    }))
    .WholeRowContent()
    [
        SNew(SButton)
        .Text(FText::FromString(bChinese
            ? TEXT("控制台正在覆盖实时 AO，点击恢复盒体或共享设置")
            : TEXT("Console overrides real-time AO. Click to restore volume or profile settings.")))
        .OnClicked_Lambda([]()
        {
            if (auto* Mode = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Toon.SSAO")))
            {
                Mode->Set(0, ECVF_SetByConsole);
                if (GEditor) { GEditor->RedrawAllViewports(); }
            }
            return FReply::Handled();
        })
    ];
    // [DeferredToon] Source preview reads real per-pixel provider validity, not project defaults.
    DetailBuilder.EditCategory(TEXT("Toon Occlusion")).AddCustomRow(FText::FromString(TEXT("AO Source 来源")))
    .WholeRowContent()
    [
        SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(bChinese
            ? TEXT("自动选择有效来源：Lumen 短程 AO / 普通天光综合遮蔽。50 查看原始遮蔽，54 查看来源，51 查看遮蔽二分。二分 AO 独立作用于直接与间接漫反射，间接光强度为 0 时仍生效；高光、反射、自发光不受此 AO 压暗。统一强度和旧分路仍只调整间接光。")
            : TEXT("Auto source: Lumen short-range AO / dynamic sky occlusion. View 50: raw AO; 54: source; 51: AO two-tone mask. AO Two-Tone independently attenuates direct + indirect diffuse, even at zero indirect intensity. Specular, reflections and emission are excluded. Unified strength and legacy controls still affect indirect only.")))
    ];
    DetailBuilder.EditCategory(TEXT("Toon Material AO")).AddCustomRow(FText::FromString(TEXT("Material AO 材质遮蔽")))
    .WholeRowContent()
    [
        SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(bChinese
            ? TEXT("仅使用材质的环境遮蔽输入，不经过实时 AO 降噪。14 查看原始值，15 查看实际衰减，16 查看有效性。独立压暗直接与间接漫反射及直接高光，间接强度为 0 时仍可用。环境反射与自发光不乘此遮蔽。原生 GI 与普通天光综合遮蔽中已有的材质 AO 保留，开启后可能叠加压暗。")
            : TEXT("Uses the material Ambient Occlusion input, without real-time AO filtering. Views 14/15/16: raw/applied/availability. Attenuates direct + indirect diffuse and direct highlights, including at zero indirect intensity. Environment reflections and emission are excluded. Material AO already in native GI and combined sky occlusion is retained; enabling this can add darkening.")))
    ];
    TArray<TPair<FName, FText>> SectionLabels;
    SectionLabels.Emplace(TEXT("Toon Language"), FText::FromString(TEXT("界面语言 / Language")));
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Sections); ++Index)
    {
        const FSection& Section = Sections[Index];
        IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(Section.Name, Section.Label);
        Category.SetSortOrder(Index);
        Category.InitiallyCollapsed(Section.bCollapsed);
        SectionLabels.Emplace(Section.Name, Section.Label);
    }

    // [DeferredToon] Apply names last: native CallInEditor buttons may otherwise
    // reset the band category's display label when selecting the component itself.
    DetailBuilder.SortCategories([SectionLabels](const TMap<FName, IDetailCategoryBuilder*>& Categories)
    {
        for (int32 Index = 0; Index < SectionLabels.Num(); ++Index)
        {
            if (IDetailCategoryBuilder* const* Category = Categories.Find(SectionLabels[Index].Key))
            {
                (*Category)->SetDisplayName(SectionLabels[Index].Value);
                (*Category)->SetSortOrder(Index - 1);
            }
        }
    });

    TArray<TWeakObjectPtr<UObject>> Objects;
    DetailBuilder.GetObjectsBeingCustomized(Objects);
    const auto Utilities = DetailBuilder.GetPropertyUtilities();
    IDetailCategoryBuilder& DistanceCategory = DetailBuilder.EditCategory(TEXT("Toon Distance LOD"));
    DistanceCategory.AddCustomRow(FText::FromString(TEXT("Distance tier preview 距离层级分色预览")))
    .WholeRowContent()
    [
        SNew(SCheckBox)
        .IsChecked_Lambda([]()
        {
            const auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Toon.DeferredVolumes.RegionDetailDebug"));
            return CVar && CVar->GetInt() != 0 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
        })
        .OnCheckStateChanged_Lambda([](ECheckBoxState State)
        {
            if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Toon.DeferredVolumes.RegionDetailDebug")))
            {
                CVar->Set(State == ECheckBoxState::Checked ? 1 : 0, ECVF_SetByConsole);
                if (GEditor) { GEditor->RedrawAllViewports(); }
            }
        })
        [ SNew(STextBlock).Text(FText::FromString(bChinese
            ? TEXT("预览所有区域层级（近：青　中：绿　远：橙　剪影：紫）")
            : TEXT("Preview all regions (near: cyan, middle: green, far: orange, silhouette: violet)"))) ]
    ];
    if (Objects.Num() && Cast<UDeferredToonShadingProfile>(Objects[0].Get())) { return; }
    DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, SharedShadingProfile))
        ->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([Utilities]() { Utilities->RequestRefresh(); }));
    // Profile edits can happen in a separate tab without rebuilding the component details.
    const auto UsesSharedDistance = [Objects]()
    {
        for (const auto& Object : Objects)
        {
            const auto* Component = Cast<UDeferredToonVolumeComponent>(Object.Get());
            if (Component && Component->SharedShadingProfile && Component->SharedShadingProfile->bOverrideDistanceTiers)
            {
                return true;
            }
        }
        return false;
    };
    for (const FName Name : {GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, DistanceTierMode),
                             GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, MiddleStartMeters),
                             GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, FarStartMeters),
                             GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, SilhouetteStartMeters),
                             GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, FixedDistanceTier)})
    {
        if (IDetailPropertyRow* Row = DetailBuilder.EditDefaultProperty(DetailBuilder.GetProperty(Name)))
        {
            Row->Visibility(TAttribute<EVisibility>::CreateLambda([UsesSharedDistance]()
            {
                return UsesSharedDistance() ? EVisibility::Collapsed : EVisibility::Visible;
            }));
        }
    }
    DistanceCategory.AddCustomRow(FText::FromString(TEXT("Distance Tier Mode 距离层级模式")))
    .Visibility(TAttribute<EVisibility>::CreateLambda([UsesSharedDistance]()
    {
        return UsesSharedDistance() ? EVisibility::Visible : EVisibility::Collapsed;
    }))
    .WholeRowContent()
    [ SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(bChinese
        ? TEXT("共享着色资产已统一控制距离层级。请在资产中调整，或取消「统一控制距离层级」以恢复本地设置。混合选择时请分别编辑。")
        : TEXT("Edit distance tiers in the shared shading profile or uncheck Override Distance Tiers there to restore local settings. Edit mixed selections separately."))) ];
    auto& SharedCategory = DetailBuilder.EditCategory(TEXT("Toon Shared Style"));
    SharedCategory.AddCustomRow(FText::FromString(TEXT("Region 区域"))).WholeRowContent()
    [ SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(bChinese
        ? TEXT("区域划分：共用资产的盒体合并覆盖，不重复叠色。不同风格按优先级选取；边缘弱化淡回底层画面。区域纹理使用资产中的世界原点、旋转和尺寸，盒体只决定范围。旧关卡默认仍为顺序叠加。")
        : TEXT("Regions merge coverage for a shared profile without stacking color. Highest-priority style wins; edge falloff fades to the underlying image. Textures use the profile's world origin, rotation and size. Existing volumes keep ordered overlays."))) ];
    SharedCategory.AddCustomRow(FText::FromString(TEXT("Shared Style 共享风格"))).WholeRowContent()
    [
        SNew(SHorizontalBox)
        + SHorizontalBox::Slot().AutoWidth().Padding(0,0,8,0)
        [
            SNew(SButton).Text(FText::FromString(bChinese ? TEXT("从当前设置新建风格资产…") : TEXT("Create Profile from Current Style…")))
            .IsEnabled(Objects.Num() == 1)
            .OnClicked_Lambda([Objects, Utilities]()
            {
                auto* Component = Cast<UDeferredToonVolumeComponent>(Objects[0].Get());
                if (!Component) { return FReply::Handled(); }
                auto* Factory = NewObject<UDataAssetFactory>();
                Factory->DataAssetClass = UDeferredToonShadingProfile::StaticClass();
                auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
                auto* Profile = Cast<UDeferredToonShadingProfile>(Tools.CreateAssetWithDialog(TEXT("ToonShadingProfile"), TEXT("/Game"),
                    UDeferredToonShadingProfile::StaticClass(), Factory, NAME_None, false));
                if (Profile && Objects[0].IsValid())
                {
                    const FScopedTransaction Transaction(NSLOCTEXT("DeferredToon", "CreateShared", "Assign shared toon shading"));
                    Component->Modify();
                    Profile->CopyFromVolume(Component);
                    Profile->MarkPackageDirty();
                    Profile->PostEditChange();
                    Component->SetSharedShadingProfile(Profile);
                    Utilities->RequestRefresh();
                }
                return FReply::Handled();
            })
        ]
        + SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).Text(FText::FromString(bChinese ? TEXT("复制为本地设置") : TEXT("Make Local Copy")))
            .OnClicked_Lambda([Objects, Utilities]()
            {
                const FScopedTransaction Transaction(NSLOCTEXT("DeferredToon", "MakeLocal", "Make toon shading local"));
                for (const auto& Object : Objects)
                {
                    if (auto* C = Cast<UDeferredToonVolumeComponent>(Object.Get()); C && C->SharedShadingProfile)
                    { C->Modify(); C->MakeShadingLocal(); }
                }
                Utilities->RequestRefresh();
                return FReply::Handled();
            })
        ]
    ];
    const bool bAnyShared = Objects.ContainsByPredicate([](const auto& Object)
    {
        const auto* C = Cast<UDeferredToonVolumeComponent>(Object.Get());
        return C && C->SharedShadingProfile;
    });
    if (bAnyShared)
    {
        // Local values remain serialized, but must not look like effective controls.
#define TOON_SHARED_FIELD(Name) DetailBuilder.HideProperty(DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, Name)));
#include "DeferredToonSharedStyleFields.inl"
#undef TOON_SHARED_FIELD
        for (const auto& Section : Sections)
        {
            const FString Name(Section.Name);
            if (Name != TEXT("Toon Shared Style") && Name != TEXT("Toon Output") && Name != TEXT("Toon Bounds")
                && Name != TEXT("Toon Distance LOD") && Name != TEXT("Toon Debug") && Name != TEXT("Toon Advanced")) { DetailBuilder.HideCategory(Section.Name); }
        }
        SharedCategory.AddCustomRow(FText::FromString(TEXT("Shared settings 共享设置"))).WholeRowContent()
        [ SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(bChinese
            ? TEXT("着色由共享资产控制。打开资产可统一修改所有引用盒体；混合选择时请分别编辑。复制为本地设置会保留当前效果并解除共享；直接清空引用则恢复盒体原先保存的设置。")
            : TEXT("Edit the profile to update every referencing volume. Edit mixed selections separately. Make Local Copy preserves the current style and detaches; clearing the reference restores the previous local settings."))) ];
        return;
    }

    // [DeferredToon] Show controls if ANY selected component needs them. An
    // invalid band array falls back to binary shading, so its endpoints and
    // binary threshold must remain editable even when Use Multiple Bands is on.
    const auto EndpointVisibility = [Objects](bool bLightEndpoint)
    {
        for (const TWeakObjectPtr<UObject>& Object : Objects)
        {
            const UDeferredToonVolumeComponent* Component = Cast<UDeferredToonVolumeComponent>(Object.Get());
            if (!Component) { return EVisibility::Visible; }
            if (Component->OutputMode == EDeferredToonVolumeOutputMode::NativeComposite)
            {
                return EVisibility::Visible;
            }
            if ((!bLightEndpoint && Component->OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade) ||
                Component->OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose)
            {
                if (!Component->bUseLightBands || Component->LightBands.Num() < 2 || !Component->LightBandColorCurve)
                {
                    return EVisibility::Visible;
                }
            }
        }
        return EVisibility::Collapsed;
    };
    for (const FName Name : {GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, LightingColorCurve),
                            GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, ShadowColorCurve)})
    {
        if (IDetailPropertyRow* Row = DetailBuilder.EditDefaultProperty(DetailBuilder.GetProperty(Name)))
        {
            const bool bLightEndpoint = Name == GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, LightingColorCurve);
            Row->Visibility(TAttribute<EVisibility>::CreateLambda([EndpointVisibility, bLightEndpoint]() { return EndpointVisibility(bLightEndpoint); }));
        }
    }
    if (IDetailPropertyRow* Row = DetailBuilder.EditDefaultProperty(DetailBuilder.GetProperty(
        GET_MEMBER_NAME_CHECKED(UDeferredToonVolumeComponent, EffectiveLightThreshold))))
    {
        Row->Visibility(TAttribute<EVisibility>::CreateLambda([Objects]()
        {
            for (const TWeakObjectPtr<UObject>& Object : Objects)
            {
                const UDeferredToonVolumeComponent* Component = Cast<UDeferredToonVolumeComponent>(Object.Get());
                if (!Component) { return EVisibility::Visible; }
                if (Component->OutputMode == EDeferredToonVolumeOutputMode::NativeComposite ||
                    ((Component->OutputMode == EDeferredToonVolumeOutputMode::DirectLightGrade ||
                      Component->OutputMode == EDeferredToonVolumeOutputMode::ToonRecompose) &&
                     (!Component->bUseLightBands || Component->LightBands.Num() < 2)))
                {
                    return EVisibility::Visible;
                }
            }
            return EVisibility::Collapsed;
        }));
    }
}

void FDeferredToonClassPaletteDetails::CustomizeHeader(TSharedRef<IPropertyHandle> Handle, FDetailWidgetRow& Header,
    IPropertyTypeCustomizationUtils& Utils)
{
    Header.NameContent()[ Handle->CreatePropertyNameWidget() ];
}

void FDeferredToonClassPaletteDetails::CustomizeChildren(TSharedRef<IPropertyHandle> Handle, IDetailChildrenBuilder& Children,
    IPropertyTypeCustomizationUtils& Utils)
{
    using FPalette = FDeferredToonClassPalette;
    const bool bChinese = DeferredToonDetailsLanguage::IsChinese();
    TArray<UObject*> Owners;
    Handle->GetOuterObjects(Owners);
    TArray<TWeakObjectPtr<UObject>> Targets;
    for (UObject* Owner : Owners) { Targets.Add(Owner); }
    const auto ActiveBands = [Targets]()
    {
        const auto Count = [](const auto* Style)
        {
            return Style->bUseLightBands ? FMath::Min(Style->LightBands.Num(), FPalette::SlotCount) : 0;
        };
        int32 Result = FPalette::SlotCount;
        for (const auto& Target : Targets)
        {
            if (const auto* Profile = Cast<UDeferredToonShadingProfile>(Target.Get()))
            {
                Result = FMath::Min(Result, Count(Profile));
            }
            else if (const auto* Component = Cast<UDeferredToonVolumeComponent>(Target.Get()))
            {
                Result = FMath::Min(Result, Count(Component));
            }
        }
        return Result;
    };
    Children.AddCustomRow(FText::FromString(TEXT("Light bands 明暗分档")))
        .Visibility(TAttribute<EVisibility>::CreateLambda([ActiveBands]()
        {
            return ActiveBands() < 2 ? EVisibility::Visible : EVisibility::Collapsed;
        }))
        .WholeRowContent()[SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(bChinese
            ? TEXT("请在明暗分档中启用多档并设置至少两档。已有配色会保留。")
            : TEXT("Enable multiple light bands and add at least two bands. Saved colors are retained.")))];
    Children.AddProperty(Handle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPalette, Curve)).ToSharedRef());
    Children.AddProperty(Handle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPalette, CurveWeight)).ToSharedRef());
    auto Slots = Handle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPalette, Overrides))->AsArray();
    uint32 Num = 0;
    if (!Slots || Slots->GetNumElements(Num) != FPropertyAccess::Success) { return; }
    for (int32 Index = 0; Index < FPalette::SlotCount && uint32(Index) < Num; ++Index)
    {
        const bool bLast = Index == FPalette::SlotCount - 1;
        const FString Label = Index == 0 ? (bChinese ? TEXT("阴影档") : TEXT("Shadow"))
            : bLast ? (bChinese ? TEXT("亮面档") : TEXT("Brightest"))
            : FString::Printf(TEXT("%s %d"), bChinese ? TEXT("过渡档") : TEXT("Transition"), Index);
        IDetailPropertyRow& Row = Children.AddProperty(Slots->GetElement(Index));
        Row.DisplayName(FText::FromString(Label));
        Row.Visibility(TAttribute<EVisibility>::CreateLambda([ActiveBands, Index, bLast]()
        {
            const int32 Count = ActiveBands();
            return Count >= 2 && (bLast || Index < Count - 1) ? EVisibility::Visible : EVisibility::Collapsed;
        }));
    }
}
