#include "Components/DeferredToonVolumeComponent.h"

#if WITH_EDITOR
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "UObject/ObjectSaveContext.h"

void UDeferredToonVolumeComponent::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
    UpdateShadowTextureSourceColors();
    Super::PreSave(ObjectSaveContext);
}

void UDeferredToonVolumeComponent::UpdateShadowTextureSourceColors()
{
    // Derive on assignment/registration/save, never on render ticks or proxy rebuild.
    if (!bPreserveShadowTextureColors) return;
    const bool bMatchingTexture = ShadowTexture && ShadowTextureColorsSource == ShadowTexture && ShadowTextureSourceColors.Num() == 3;
    if (bMatchingTexture && (!ShadowTexture->Source.IsValid()
        || (ShadowTextureColorsSourceId == ShadowTexture->Source.GetId() && bShadowTextureColorsSRGB == ShadowTexture->SRGB)))
    {
        return;
    }
    ShadowTextureColorsSource = nullptr;
    ShadowTextureSourceColors.Reset();
    if (!ShadowTexture) return;
    if (!ShadowTexture || !ShadowTexture->Source.IsValid()
        || ShadowTexture->Source.GetNumBlocks() != 1 || ShadowTexture->Source.GetNumLayers() != 1)
    {
        UE_LOG(LogTemp, Warning, TEXT("Toon texture palette: select a 2D texture with a single source image. Continuous texture blending retained."));
        return;
    }
    FImage Image;
    if (!ShadowTexture->Source.GetMipImage(Image, 0) || Image.SizeX <= 0 || Image.SizeY <= 0 || Image.NumSlices != 1)
    {
        UE_LOG(LogTemp, Warning, TEXT("Toon texture palette: unable to read the texture source. Continuous texture blending retained."));
        return;
    }

    // Fixed stratified samples bound clustering work and avoid camera/time seeds.
    // Source gamma follows the texture's sRGB setting; stored palette is linear.
    TArray<FLinearColor> Samples;
    const int32 CountX = FMath::Min(Image.SizeX, 64);
    const int32 CountY = FMath::Min(Image.SizeY, 64);
    Samples.Reserve(CountX * CountY);
    FVector3f Mean(0.0f);
    float TotalWeight = 0.0f;
    for (int32 Y = 0; Y < CountY; ++Y)
    {
        for (int32 X = 0; X < CountX; ++X)
        {
            const int32 PixelX = int32((int64(2 * X + 1) * Image.SizeX) / (2 * CountX));
            const int32 PixelY = int32((int64(2 * Y + 1) * Image.SizeY) / (2 * CountY));
            FLinearColor Color = Image.GetOnePixelLinear(PixelX, PixelY);
            if (!FMath::IsFinite(Color.R) || !FMath::IsFinite(Color.G) || !FMath::IsFinite(Color.B)
                || !FMath::IsFinite(Color.A) || Color.A <= 0.05f)
            {
                continue;
            }
            Color.R = FMath::Clamp(Color.R, 0.0f, 65504.0f);
            Color.G = FMath::Clamp(Color.G, 0.0f, 65504.0f);
            Color.B = FMath::Clamp(Color.B, 0.0f, 65504.0f);
            Color.A = FMath::Clamp(Color.A, 0.0f, 1.0f);
            Samples.Add(Color);
            Mean += FVector3f(Color.R, Color.G, Color.B) * Color.A;
            TotalWeight += Color.A;
        }
    }
    if (Samples.IsEmpty())
    {
        UE_LOG(LogTemp, Warning, TEXT("Toon texture palette: no visible source samples. Continuous texture blending retained."));
        return;
    }
    Mean /= TotalWeight;
    const auto RGB = [](const FLinearColor& Color) { return FVector3f(Color.R, Color.G, Color.B); };
    const auto Distance = [](FVector3f A, FVector3f B) { return (A - B).SizeSquared(); };

    FVector3f Centers[3];
    float BestDistance = TNumericLimits<float>::Max();
    for (const FLinearColor& Color : Samples)
    {
        const float D = Distance(RGB(Color), Mean);
        if (D < BestDistance) { BestDistance = D; Centers[0] = RGB(Color); }
    }
    for (int32 Index = 1; Index < 3; ++Index)
    {
        float Furthest = -1.0f;
        for (const FLinearColor& Color : Samples)
        {
            float D = Distance(RGB(Color), Centers[0]);
            for (int32 Previous = 1; Previous < Index; ++Previous)
            {
                D = FMath::Min(D, Distance(RGB(Color), Centers[Previous]));
            }
            D *= Color.A;
            if (D > Furthest) { Furthest = D; Centers[Index] = RGB(Color); }
        }
    }
    for (int32 Iteration = 0; Iteration < 12; ++Iteration)
    {
        FVector3f Sums[3] = {FVector3f(0.0f), FVector3f(0.0f), FVector3f(0.0f)};
        float Weights[3] = {};
        for (const FLinearColor& Color : Samples)
        {
            int32 Nearest = 0;
            for (int32 Index = 1; Index < 3; ++Index)
            {
                if (Distance(RGB(Color), Centers[Index]) < Distance(RGB(Color), Centers[Nearest])) { Nearest = Index; }
            }
            Sums[Nearest] += RGB(Color) * Color.A;
            Weights[Nearest] += Color.A;
        }
        for (int32 Index = 0; Index < 3; ++Index)
        {
            if (Weights[Index] > 0.0f) { Centers[Index] = Sums[Index] / Weights[Index]; }
        }
    }

    TArray<FLinearColor> Palette;
    for (const FVector3f& Center : Centers)
    {
        // Snap centroids back to actual source colors instead of inventing colors.
        const FLinearColor* Representative = &Samples[0];
        for (const FLinearColor& Color : Samples)
        {
            if (Distance(RGB(Color), Center) < Distance(RGB(*Representative), Center)) { Representative = &Color; }
        }
        Palette.Add(FLinearColor(Representative->R, Representative->G, Representative->B, 1.0f));
    }
    Palette.StableSort([](const FLinearColor& A, const FLinearColor& B) { return A.GetLuminance() < B.GetLuminance(); });
    ShadowTextureSourceColors = MoveTemp(Palette);
    ShadowTextureColorsSource = ShadowTexture;
    ShadowTextureColorsSourceId = ShadowTexture->Source.GetId();
    bShadowTextureColorsSRGB = ShadowTexture->SRGB;
    MarkRenderStateDirty();
    UE_LOG(LogTemp, Display, TEXT("Toon texture palette extracted from %s: %s / %s / %s"),
        *ShadowTexture->GetName(), *ShadowTextureSourceColors[0].ToString(), *ShadowTextureSourceColors[1].ToString(), *ShadowTextureSourceColors[2].ToString());
}
#endif
