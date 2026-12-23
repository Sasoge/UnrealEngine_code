#pragma once

#include "CoreMinimal.h"

// Conservative input-resolution work bounds. Keep seed geometry fullscreen so
// the separable filter can sample the entire kernel at a work-rectangle edge.
namespace DeferredToonAOViewport
{
    inline FIntRect Expand(const FIntRect& Rect, int32 X, int32 Y, const FIntRect& View)
    {
        return FIntRect(FMath::Max(View.Min.X, Rect.Min.X - X), FMath::Max(View.Min.Y, Rect.Min.Y - Y),
            FMath::Min(View.Max.X, Rect.Max.X + X), FMath::Min(View.Max.Y, Rect.Max.Y + Y));
    }

    inline FIntRect Project(const FBox& Bounds, const FMatrix& ViewProjection, const FIntRect& View)
    {
        if (!Bounds.IsValid) { return View; }
        FVector2D Min(DBL_MAX, DBL_MAX), Max(-DBL_MAX, -DBL_MAX);
        for (int32 Corner = 0; Corner < 8; ++Corner)
        {
            const FVector P((Corner & 1) ? Bounds.Max.X : Bounds.Min.X,
                (Corner & 2) ? Bounds.Max.Y : Bounds.Min.Y, (Corner & 4) ? Bounds.Max.Z : Bounds.Min.Z);
            const FVector4 Clip = ViewProjection.TransformFVector4(FVector4(P, 1));
            // Boxes crossing the camera plane cannot be bounded by corner
            // projection. Fall back instead of risking missing coverage.
            if (!FMath::IsFinite(Clip.W) || Clip.W <= UE_SMALL_NUMBER) { return View; }
            const FVector2D NDC(Clip.X / Clip.W, -Clip.Y / Clip.W);
            if (!FMath::IsFinite(NDC.X) || !FMath::IsFinite(NDC.Y)) { return View; }
            Min.X = FMath::Min(Min.X, NDC.X); Min.Y = FMath::Min(Min.Y, NDC.Y);
            Max.X = FMath::Max(Max.X, NDC.X); Max.Y = FMath::Max(Max.Y, NDC.Y);
        }
        if (Max.X < -1 || Max.Y < -1 || Min.X > 1 || Min.Y > 1) { return FIntRect(View.Min, View.Min); }
        // Clamp before conversion to integer, including extremely close boxes.
        const auto Pixel = [](double N, int32 Origin, int32 Size)
        { return Origin + (FMath::Clamp(N, -1.0, 1.0) * 0.5 + 0.5) * Size; };
        const FIntRect Projected(FMath::FloorToInt(Pixel(Min.X, View.Min.X, View.Width())),
            FMath::FloorToInt(Pixel(Min.Y, View.Min.Y, View.Height())),
            FMath::CeilToInt(Pixel(Max.X, View.Min.X, View.Width())),
            FMath::CeilToInt(Pixel(Max.Y, View.Min.Y, View.Height())));
        return Expand(Projected, 2, 2, View);
    }

    struct FWorkRects
    {
        FIntRect Valid, Temporal, Spatial, Horizontal;
        FWorkRects() = default;
        FWorkRects(const FIntRect& Coverage, const FIntRect& View, int32 Radius)
        {
            Valid = Expand(Coverage, 8, 8, View); // Prewarm motion/history guard.
            Temporal = Expand(Valid, 3, 3, View); // Opening + dark-support taps.
            Spatial = Expand(Temporal, 1, 1, View); // Temporal neighborhood clamp.
            Horizontal = Expand(Spatial, 0, Radius, View); // Vertical filter taps.
        }
        FIntRect ForStage(int32 Stage, FIntPoint Direction, const FIntRect& View) const
        {
            if (Stage == 0) { return View; }
            if (Stage == 1) { return Direction.X != 0 ? Horizontal : Spatial; }
            return (Stage == 5 || Stage == 7) ? Valid : Temporal;
        }
    };
}
