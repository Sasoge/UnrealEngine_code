#pragma once

// Shared by the CPU projection, BarSamplesCS and BarCoveragePS.
// Strides count float4 elements. The tile high bit distinguishes a row patch
// offset from a segment index. Keep all indices relative to this view.
#define TOON_BAR_TILE_SIZE 8
#define TOON_BAR_PATCH_BIT 0x80000000u
#define TOON_BAR_SEGMENT_STRIDE 3
#define TOON_BAR_SAMPLE_STRIDE 6
#define TOON_WINDOW_PLANE_STRIDE 6
#define TOON_WINDOW_SAMPLE_STRIDE 4

// Conservative CPU bounds and the matching PS fade limits, in render pixels.
#define TOON_ROW_OVERLAP_WIDTH 5.5f
#define TOON_ROW_OVERLAP_PITCH_SCALE 2.3f
#define TOON_ROW_OVERLAP_DENSITY 0.62f
// Only a row whose rods cover more than a full pitch gets the wider bound.
#define TOON_ROW_STACK_DENSITY 1.25f
#define TOON_ROW_STACK_WIDTH 9.0f
