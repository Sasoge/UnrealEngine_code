// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorSceneTextureShrink.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEditorSceneTextureShrinkTest, "Engine.Renderer.EditorSceneTextureShrink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEditorSceneTextureShrinkTest::RunTest(const FString& Parameters)
{
	const FIntPoint Large(2564, 1344);
	const FIntPoint Small(1588, 832);
	const FIntPoint Other(1600, 900);
	FIntPoint Allocated = Large;
	FEditorSceneTextureShrink State;
	auto Draw = [&](uint64 Frame, FIntPoint Request, bool bCapture = false)
	{
		Allocated = State.Update(Frame, Request, Allocated, bCapture, Frame * 0.5, 2.0);
		return Allocated;
	};

	for (uint64 Frame = 1; Frame <= 8; ++Frame)
	{
		TestTrue(TEXT("Dragging retains the larger allocation"), Draw(Frame, (Frame & 1) ? Small : Other) == Large);
	}
	for (uint64 Frame = 9; Frame <= 13; ++Frame)
	{
		TestTrue(TEXT("Wait for complete stable frames"), Draw(Frame, Small) == Large);
	}
	TestTrue(TEXT("Shrink at the deadline"), Draw(14, Small) == Small);
	TestTrue(TEXT("A larger request wins immediately"), Draw(14, Large) == Large);
	TestTrue(TEXT("No stale deadline after growth"), Draw(15, Small) == Large);

	// Multiple view families, including a capture, contribute to the two axes independently.
	for (uint64 Frame = 16; Frame <= 24; ++Frame)
	{
		Draw(Frame, Small);
		Draw(Frame, FIntPoint(1920, 720));
		Draw(Frame, FIntPoint(640, 1080), true);
	}
	TestTrue(TEXT("The first small view retains the full frame maximum"), Draw(25, Small) == FIntPoint(1920, 1080));

	State = FEditorSceneTextureShrink();
	Allocated = Large;
	for (uint64 Frame = 1; Frame <= 12; ++Frame)
	{
		TestTrue(TEXT("Capture-only frames cannot shrink a viewport"), Draw(Frame, Small, true) == Large);
	}
	for (uint64 Frame = 13; Frame <= 16; ++Frame)
	{
		Draw(Frame, Small);
	}
	TestTrue(TEXT("Inactive time does not complete a shrink"), Draw(40, Small) == Large);
	Draw(41, Small);
	Draw(42, Small);
	Draw(43, Small);
	Draw(44, Small);
	TestTrue(TEXT("New demand cancels a pending shrink"), Draw(45, Other) == Large);
	// Do not require a draw on every single engine tick. A short positive delay should also
	// work when the time between rendered frames exceeds that delay.
	State = FEditorSceneTextureShrink();
	State.Update(2, Small, Large, false, 0.0, 0.01);
	State.Update(4, Small, Large, false, 0.1, 0.01);
	TestTrue(TEXT("Throttled viewport can settle"), State.Update(6, Small, Large, false, 0.2, 0.01) == Small);
	return true;
}

#endif
