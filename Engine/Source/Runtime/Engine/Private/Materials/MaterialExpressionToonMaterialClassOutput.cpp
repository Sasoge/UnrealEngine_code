// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialExpressionToonMaterialClassOutput.h"
#include "MaterialCompiler.h"

UMaterialExpressionToonMaterialClassOutput::UMaterialExpressionToonMaterialClassOutput(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
#if WITH_EDITORONLY_DATA
    MenuCategories.Add(NSLOCTEXT("MaterialExpressionToonMaterialClassOutput", "Category", "Toon"));
#endif
#if WITH_EDITOR
    Outputs.Reset();
#endif
}

#if WITH_EDITOR
int32 UMaterialExpressionToonMaterialClassOutput::Compile(FMaterialCompiler* Compiler, int32 OutputIndex)
{
    const int32 Value = ClassId.IsConnected() ? Compiler->ForceCast(ClassId.Compile(Compiler), MCT_Float1) : Compiler->Constant(static_cast<float>(MaterialClass));
    return Compiler->CustomOutput(this, OutputIndex, Value);
}

void UMaterialExpressionToonMaterialClassOutput::GetCaption(TArray<FString>& OutCaptions) const
{
    OutCaptions.Add(TEXT("Toon Material Class / 材质分类"));
}
#endif
