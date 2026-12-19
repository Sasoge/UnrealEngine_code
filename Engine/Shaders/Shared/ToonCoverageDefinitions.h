#pragma once

// Shared by the CPU projection, BarSamplesCS and BarCoveragePS.
// Strides count float4 elements. The tile high bit distinguishes a row patch
// offset from a segment index. Keep all indices relative to this view.
#define TOON_BAR_TILE_SIZE 8
#define TOON_BAR_PATCH_BIT 0x80000000u
#define TOON_BAR_SEGMENT_STRIDE 3
#define TOON_BAR_SAMPLE_STRIDE 6
