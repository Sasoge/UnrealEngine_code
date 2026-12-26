#include "DeferredToonBVH.h"
#include "Components/DecalComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponentCube.h"
#include "Engine/TextureRenderTargetCube.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "UObject/StrongObjectPtr.h"

namespace ToonMirrorCapture
{
static TWeakObjectPtr<UWorld> Owner;
}

void ClearToonMirrorCapture(UWorld* World)
{
    if (!World || ToonMirrorCapture::Owner.Get(true) == World)
    {
        ToonMirrorCapture::Owner.Reset();
        SetToonMirrorSurface(nullptr, FVector::ZeroVector, FBox(ForceInit), nullptr, nullptr);
    }
}

namespace ToonMirrorCapture
{
static void Capture(const TArray<FString>& Args, UWorld* World)
{
    if (!Args.IsEmpty() && Args[0].Equals(TEXT("clear"), ESearchCase::IgnoreCase))
    {
        ClearToonMirrorCapture(nullptr);
        return;
    }
    if (!World || !World->Scene)
    {
        return;
    }
    int32 Size = 512;
    if ((!Args.IsEmpty() && !LexTryParseString(Size, *Args[0])) || (Size != 256 && Size != 512 && Size != 1024) ||
        (Args.Num() > 1 && Args.Num() != 4))
    {
        UE_LOG(LogTemp, Warning, TEXT("Toon.SDF.Capture [256|512|1024] [X Y Z] or Toon.SDF.Capture clear"));
        return;
    }
    FVector Eye = World->ViewLocationsRenderedLastFrame.IsEmpty() ? FVector::ZeroVector : World->ViewLocationsRenderedLastFrame[0];
    if (APlayerController* PC = World->GetFirstPlayerController())
    {
        FRotator Rotation;
        PC->GetPlayerViewPoint(Eye, Rotation);
    }
    const bool bManual = Args.Num() == 4;
    if (bManual && (!LexTryParseString(Eye.X, *Args[1]) || !LexTryParseString(Eye.Y, *Args[2]) ||
                    !LexTryParseString(Eye.Z, *Args[3]) || Eye.ContainsNaN()))
    {
        UE_LOG(LogTemp, Warning, TEXT("Toon.SDF.Capture needs finite world coordinates in cm"));
        return;
    }
    USceneComponent* Receiver = nullptr;
    double Best = TNumericLimits<double>::Max();
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (It->IsHidden() || It->IsTemporarilyHiddenInEditor()) { continue; }
        TInlineComponentArray<USceneComponent*> Components(*It);
        for (USceneComponent* C : Components)
        {
            if (!C->IsRegistered() || !C->IsVisible() || C->bHiddenInGame || !C->ComponentHasTag(TEXT("ToonReflection")) ||
                (!C->IsA<UPrimitiveComponent>() && !C->IsA<UDecalComponent>())) { continue; }
            const double Distance = C->Bounds.GetBox().ComputeSquaredDistanceToPoint(Eye);
            if (Distance < Best) { Receiver = C; Best = Distance; }
        }
    }
    if (!Receiver)
    {
        UE_LOG(LogTemp, Warning, TEXT("Toon.SDF.Capture: no visible component with ToonReflection tag"));
        return;
    }

    // A component may include the supporting pole. The depth test in the shader corrects parallax.
    const FVector Origin = bManual ? Eye : Receiver->Bounds.Origin +
        (Receiver->IsA<UDecalComponent>() ? FVector(0, 0, 50) : FVector::ZeroVector);
    const double Start = FPlatformTime::Seconds();
    TStrongObjectPtr<USceneCaptureComponentCube> Cube(NewObject<USceneCaptureComponentCube>(GetTransientPackage()));
    Cube->bCaptureEveryFrame = false;
    Cube->bCaptureOnMovement = false;
    Cube->bUseRayTracingIfEnabled = false;
    Cube->ShowFlags.SetTemporalAA(false);
    Cube->ShowFlags.SetAntiAliasing(false);
    Cube->ShowFlags.SetMotionBlur(false);
    Cube->ShowFlags.SetDynamicShadows(false);
    Cube->ShowFlags.SetTranslucency(false);
    Cube->ShowFlags.SetPostProcessing(false);
    Cube->ShowFlags.SetFog(false);
    Cube->ShowFlags.SetAtmosphere(false);
    Cube->SetWorldLocation(Origin);
    if (auto* Primitive = Cast<UPrimitiveComponent>(Receiver)) { Cube->HideComponent(Primitive); }
    Cube->RegisterComponentWithWorld(World);
    TStrongObjectPtr<UTextureRenderTargetCube> Color(NewObject<UTextureRenderTargetCube>(GetTransientPackage()));
    TStrongObjectPtr<UTextureRenderTargetCube> Depth(NewObject<UTextureRenderTargetCube>(GetTransientPackage()));
    auto Sample = [&](UTextureRenderTargetCube* Target, EPixelFormat Format, ESceneCaptureSource Source, const TCHAR* Name)
    {
        Target->bForceLinearGamma = true;
        Target->Init(Size, Format);
        Target->UpdateResourceImmediate(false);
        Cube->TextureTarget = Target;
        Cube->CaptureSource = Source;
        Cube->ProfilingEventName = Name;
        Cube->CaptureScene();
    };
    Sample(Color.Get(), PF_B8G8R8A8, SCS_BaseColor, TEXT("ToonMirrorBaseColor"));
    Sample(Depth.Get(), PF_R16F, SCS_SceneDepth, TEXT("ToonMirrorDepth"));
    Cube->UnregisterComponent();
    Owner = World;
    SetToonMirrorSurface(World->Scene, Origin, Receiver->Bounds.GetBox().ExpandBy(5.0),
        Color->GameThread_GetRenderTargetResource(), Depth->GameThread_GetRenderTargetResource());
    UE_LOG(LogTemp, Display, TEXT("ToonMirror: %s at %s, cube %d, %.2f MiB, submitted in %.2f ms"),
        *Receiver->GetOwner()->GetActorNameOrLabel(), *Origin.ToString(), Size, 36.0 * Size * Size / 1048576.,
        (FPlatformTime::Seconds() - Start) * 1000.0);
}
static FAutoConsoleCommandWithWorldAndArgs Command(TEXT("Toon.SDF.Capture"),
    TEXT("Capture unlit base color and depth near closest ToonReflection component. [256|512|1024] [X Y Z] or clear."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Capture), ECVF_Cheat);
}
