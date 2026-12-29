// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// The debug snapshot (CapabilityDebug::Collect): row order, blockers, the CouldActivate column, filters and the console.

#include "CapabilitiesTestWorld.h"

#include "Capabilities/CapabilityDebug.h"
#include "Engine/Engine.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

namespace CapDebugTests
{
	int32 CountPassingRows(const FCapabilityDebugSnapshot& Snapshot)
	{
		int32 Count = 0;
		for (const FCapabilityDebugRow& Row : Snapshot.Rows)
		{
			Count += CapabilityDebug::PassesFilter(Row) ? 1 : 0;
		}
		return Count;
	}

	FCapabilityDebugSnapshot TickAndCollect(const FTestWorld& W)
	{
		W.System()->TickCapabilities(0.1f);
		return CapabilityDebug::Collect(W.World);
	}
}

using namespace CapDebugTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugRowOrderTest, "Capabilities.Core.Debug.RowsFollowSchedule", CapTests::Flags)
bool FCapTestsDebugRowOrderTest::RunTest(const FString&)
{
	// The second actor registers later but sits in an earlier group: rows follow the global schedule, not components.
	FTestWorld W;
	ACapTestActor* First = W.Begin();
	UCapProbeA* Late = Add<UCapProbeA>(First);
	Late->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	ACapTestActor* Second = W.Begin();
	UCapProbeB* Early = Add<UCapProbeB>(Second);
	Early->Configure(ECapabilityTickGroup::Movement, 0, {});
	FTestWorld::Finish(First);
	FTestWorld::Finish(Second);

	const FCapabilityDebugSnapshot Snapshot = TickAndCollect(W);
	if (!TestEqual(TEXT("two rows"), Snapshot.Rows.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("the earlier-group capability registered later"), Early->GetRegisterOrder() > Late->GetRegisterOrder());
	TestEqual(TEXT("first row: the earlier group"), Snapshot.Rows[0].RegisterOrder, Early->GetRegisterOrder());
	TestEqual(TEXT("second row: the later group"), Snapshot.Rows[1].RegisterOrder, Late->GetRegisterOrder());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugParentBlockerTest, "Capabilities.Core.Debug.ParentBlockerOnChildRow", CapTests::Flags)
bool FCapTestsDebugParentBlockerTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Blocker = Add<UCapProbeA>(Actor);
	Blocker->BlockTagWhenActive = Tag(TEXT("CapTest.Move"));
	Blocker->bWant = true;
	UCapProbeB* Blocked = Add<UCapProbeB>(Actor);
	Blocked->Configure(ECapabilityTickGroup::Gameplay, 0, {Tag(TEXT("CapTest.Move.Dash"))});
	FTestWorld::Finish(Actor);

	const FCapabilityDebugSnapshot Snapshot = TickAndCollect(W);
	if (!TestEqual(TEXT("two rows"), Snapshot.Rows.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("the child row names the parent tag"), Snapshot.Rows[1].Blockers.Contains(TEXT("CapTest.Move")));
	TestTrue(TEXT("and the blocker"), Snapshot.Rows[1].Blockers.Contains(Blocker->GetName()));
	TestEqual(TEXT("the unblocked row shows none"), Snapshot.Rows[0].Blockers, FString(TEXT("-")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugActiveRowTest, "Capabilities.Core.Debug.ActiveRowCouldActivateNotApplicable", CapTests::Flags)
bool FCapTestsDebugActiveRowTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	Add<UCapProbeA>(Actor)->bWant = true;
	FTestWorld::Finish(Actor);

	const FCapabilityDebugSnapshot Snapshot = TickAndCollect(W);
	if (!TestEqual(TEXT("one row"), Snapshot.Rows.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("active"), Snapshot.Rows[0].bActive);
	TestFalse(TEXT("CouldActivate does not apply to an active row"), Snapshot.Rows[0].bCouldActivateApplicable);
	TestFalse(TEXT("and reads false"), Snapshot.Rows[0].bCouldActivate);
	TestTrue(TEXT("the snapshot carries the frame"), Snapshot.FrameSerial > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugFilterTest, "Capabilities.Core.Debug.FilterNarrowsAndClears", CapTests::Flags)
bool FCapTestsDebugFilterTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	Add<UCapProbeA>(Actor)->SetDebugCategory(TEXT("Locomotion"));
	Add<UCapProbeB>(Actor);
	FTestWorld::Finish(Actor);

	const FCapabilityDebugSnapshot Snapshot = TickAndCollect(W);
	TestEqual(TEXT("two rows"), Snapshot.Rows.Num(), 2);
	CapabilityDebug::SetFilter(TEXT("locomotion"));
	TestEqual(TEXT("by category, any case"), CountPassingRows(Snapshot), 1);
	CapabilityDebug::SetFilter(TEXT("capprobeb"));
	TestEqual(TEXT("by class, any case"), CountPassingRows(Snapshot), 1);
	CapabilityDebug::SetFilter(Actor->GetName());
	TestEqual(TEXT("by owner"), CountPassingRows(Snapshot), 2);
	CapabilityDebug::SetFilter(FString());
	TestEqual(TEXT("clearing restores every row"), CountPassingRows(Snapshot), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugDumpTest, "Capabilities.Core.Debug.DumpCommandRecognised", CapTests::Flags)
bool FCapTestsDebugDumpTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	Add<UCapProbeA>(Actor);
	FTestWorld::Finish(Actor);
	TickAndCollect(W);
	// Console routing only: what the dump printed is not checked here.
	TestTrue(TEXT("capabilities.Dump is a console command"), GEngine->Exec(W.World, TEXT("capabilities.Dump")));
	return true;
}

#endif
