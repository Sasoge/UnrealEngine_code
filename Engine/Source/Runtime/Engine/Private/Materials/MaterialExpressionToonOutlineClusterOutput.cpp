// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialExpressionToonOutlineClusterOutput.h"
#include "MaterialCompiler.h"

UMaterialExpressionToonOutlineClusterOutput::UMaterialExpressionToonOutlineClusterOutput(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
#if WITH_EDITORONLY_DATA
    MenuCategories.Add(NSLOCTEXT("MaterialExpressionToonOutlineClusterOutput", "Category", "Toon"));
#endif
#if WITH_EDITOR
    Outputs.Reset();
#endif
}

#if WITH_EDITOR
int32 UMaterialExpressionToonOutlineClusterOutput::Compile(FMaterialCompiler* Compiler, int32 OutputIndex)
{
    const int32 Value = Mask.IsConnected() ? Compiler->ForceCast(Mask.Compile(Compiler), MCT_Float1) : Compiler->Constant(1.0f);
    return Compiler->CustomOutput(this, OutputIndex, Value);
}

void UMaterialExpressionToonOutlineClusterOutput::GetCaption(TArray<FString>& OutCaptions) const
{
    OutCaptions.Add(TEXT("Toon Outline Cluster / 合并内部深度描边"));
}
#endif
