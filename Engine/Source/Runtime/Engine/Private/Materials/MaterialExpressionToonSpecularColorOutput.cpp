// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialExpressionToonSpecularColorOutput.h"
#include "MaterialCompiler.h"

#define LOCTEXT_NAMESPACE "MaterialExpressionToonSpecularColorOutput"

UMaterialExpressionToonSpecularColorOutput::UMaterialExpressionToonSpecularColorOutput(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
#if WITH_EDITORONLY_DATA
    MenuCategories.Add(LOCTEXT("Category", "Toon"));
#endif
#if WITH_EDITOR
    Outputs.Reset();
#endif
}

#if WITH_EDITOR
int32 UMaterialExpressionToonSpecularColorOutput::Compile(FMaterialCompiler* Compiler, int32 OutputIndex)
{
    const FMaterialShadingModelField Models = Compiler->GetMaterialShadingModels();
    if (!Models.HasOnlyShadingModel(MSM_DefaultLit) && !Models.HasOnlyShadingModel(MSM_Toon))
    {
        return Compiler->Errorf(TEXT("Toon Specular Color requires Default Lit or Toon. Other shading models reserve Custom Data for their native material properties."));
    }
    if (OutputIndex != 0)
    {
        return Compiler->Errorf(TEXT("Invalid Toon Specular Color output index."));
    }
    const int32 Value = Color.IsConnected() ? Color.Compile(Compiler)
        : Compiler->Constant3(ConstColor.R, ConstColor.G, ConstColor.B);
    return Compiler->CustomOutput(this, OutputIndex, Compiler->Saturate(Compiler->ForceCast(Value, MCT_Float3)));
}

void UMaterialExpressionToonSpecularColorOutput::GetCaption(TArray<FString>& OutCaptions) const
{
    OutCaptions.Add(TEXT("Toon Specular Color / 高光颜色"));
}

FExpressionInput* UMaterialExpressionToonSpecularColorOutput::GetInput(int32 InputIndex)
{
    return InputIndex == 0 ? &Color : nullptr;
}

FName UMaterialExpressionToonSpecularColorOutput::GetInputName(int32 InputIndex) const
{
    return InputIndex == 0 ? FName(TEXT("Color")) : NAME_None;
}

FText UMaterialExpressionToonSpecularColorOutput::GetKeywords() const
{
    return LOCTEXT("Keywords", "Highlight Specular Color 高光 颜色 材质");
}
#endif

#undef LOCTEXT_NAMESPACE
