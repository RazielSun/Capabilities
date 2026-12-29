// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// The on-screen views over the debug snapshot: CapabilityDebug::MakeTextLines (pure), CollectActor and FindDebugTarget,
// the `showdebug capabilities` hook and the `Capabilities` Gameplay Debugger category. What they draw is not checked here.

#include "CapabilitiesTestWorld.h"

#include "Capabilities/CapabilityDebug.h"

// The Gameplay Debugger headers come through CapabilitiesTestWorld.h: in a unity file they must precede every
// `using namespace CapTests` (their `Flags` parameter would shadow CapTests::Flags).

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

namespace CapDebugViewTests
{
	FCapabilityDebugRow MakeRow(const TCHAR* Owner, const TCHAR* Class)
	{
		FCapabilityDebugRow Row;
		Row.OwnerName = Owner;
		Row.ComponentName = TEXT("Caps");
		Row.DebugCategory = TEXT("None");
		Row.ClassName = Class;
		Row.TickGroupName = TEXT("Gameplay");
		Row.CapabilityTags = TEXT("-");
		Row.Blockers = TEXT("-");
		Row.Requirements = TEXT("-");
		Row.ActivePublications = TEXT("-");
		Row.NetMode = TEXT("Local");
		Row.NetSide = TEXT("-");
		Row.bCouldActivate = true;
		Row.bCouldActivateApplicable = true;
		return Row;
	}

	/** Lines joined, so a mismatch reports both texts. */
	FString Join(const TArray<FString>& Lines) { return FString::Join(Lines, TEXT("\n")); }

	TArray<FString> Texts(const TArray<FCapabilityDebugTextLine>& Lines)
	{
		TArray<FString> Out;
		for (const FCapabilityDebugTextLine& Line : Lines)
		{
			Out.Add(Line.Text);
		}
		return Out;
	}

	/** The line of the row whose class is Class, or null. */
	const FCapabilityDebugTextLine* FindLine(const TArray<FCapabilityDebugTextLine>& Lines, const FString& Class)
	{
		return Lines.FindByPredicate([&Class](const FCapabilityDebugTextLine& Line)
		{
			return Line.Kind != ECapabilityDebugLineKind::Header && Line.Text.Contains(TEXT("  ") + Class + TEXT("  "));
		});
	}
}

using namespace CapDebugViewTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugViewTextLinesTest, "Capabilities.Core.DebugView.TextLinesFromRows", CapTests::Flags)
bool FCapTestsDebugViewTextLinesTest::RunTest(const FString&)
{
	// Plain rows in, exact lines out: the format both on-screen views draw.
	FCapabilityDebugSnapshot Snapshot;
	Snapshot.FrameSerial = 42;
	FCapabilityDebugRow Dash = MakeRow(TEXT("Hero"), TEXT("Dash"));
	Dash.bActive = true;
	Dash.bCouldActivate = false;
	Dash.bCouldActivateApplicable = false;
	Dash.TickGroupName = TEXT("Movement");
	Dash.TickGroupOrder = 2;
	Dash.Duration = 0.25f;
	Dash.DebugCategory = TEXT("Locomotion");
	Dash.CapabilityTags = TEXT("Capability.Movement.Dash");
	Dash.ActivePublications = TEXT("State.Dashing(Dash)");
	FCapabilityDebugRow Sprint = MakeRow(TEXT("Hero"), TEXT("Sprint"));
	Sprint.bCouldActivate = false;
	Sprint.Duration = 1.5f;
	Sprint.CapabilityTags = TEXT("Capability.Movement.Sprint");
	Sprint.Blockers = TEXT("Capability.Movement(Stun)");
	Sprint.ActivePublications = Dash.ActivePublications;
	FCapabilityDebugRow Fire = MakeRow(TEXT("Hero"), TEXT("Fire"));
	Fire.bRequirementsMet = false;
	Fire.Requirements = TEXT("missing:State.Armed");
	Fire.ActivePublications = Dash.ActivePublications;
	FCapabilityDebugRow Emote = MakeRow(TEXT("Guard"), TEXT("Emote"));
	Emote.bSleeping = true;
	Emote.Requirements = TEXT("met");
	FCapabilityDebugRow Look = MakeRow(TEXT("Guard"), TEXT("Look"));
	Look.NetMode = TEXT("Crumb");
	Look.NetSide = TEXT("ctl");
	Look.LastSeq = 7;
	Snapshot.Rows = {Dash, Sprint, Fire, Emote, Look};

	const TArray<FCapabilityDebugTextLine> Lines = CapabilityDebug::MakeTextLines(Snapshot);
	const TArray<FString> Expected = {
		TEXT("Capabilities: 5 rows, 1 active, frame 42"),
		TEXT("Hero (Caps)  published=State.Dashing(Dash)"),
		TEXT("  active  Dash  Movement/2  0.25s  [Locomotion]  tags=Capability.Movement.Dash  blockers=-  requirements=-"),
		TEXT("  blocked  Sprint  Gameplay/0  1.50s  tags=Capability.Movement.Sprint  blockers=Capability.Movement(Stun)  requirements=-"),
		TEXT("  unmet  Fire  Gameplay/0  0.00s  tags=-  blockers=-  requirements=missing:State.Armed"),
		TEXT("Guard (Caps)  published=-"),
		TEXT("  sleeping  Emote  Gameplay/0  0.00s  tags=-  blockers=-  requirements=met"),
		TEXT("  idle  Look  Gameplay/0  0.00s  tags=-  blockers=-  requirements=-  net=Crumb/ctl seq=7 queued=0"),
	};
	TestEqual(TEXT("the lines"), Join(Texts(Lines)), Join(Expected));
	if (Lines.Num() == Expected.Num())
	{
		const TArray<ECapabilityDebugLineKind> Kinds = {ECapabilityDebugLineKind::Header, ECapabilityDebugLineKind::Header,
			ECapabilityDebugLineKind::Active, ECapabilityDebugLineKind::Blocked, ECapabilityDebugLineKind::Unmet,
			ECapabilityDebugLineKind::Header, ECapabilityDebugLineKind::Sleeping, ECapabilityDebugLineKind::Idle};
		for (int32 Index = 0; Index < Kinds.Num(); ++Index)
		{
			TestTrue(*FString::Printf(TEXT("line %d kind"), Index), Lines[Index].Kind == Kinds[Index]);
		}
	}
	TestEqual(TEXT("active is green"), FString(CapabilityDebug::GetLineColorName(ECapabilityDebugLineKind::Active)), FString(TEXT("green")));
	TestEqual(TEXT("blocked is red"), FString(CapabilityDebug::GetLineColorName(ECapabilityDebugLineKind::Blocked)), FString(TEXT("red")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugViewFilterTest, "Capabilities.Core.DebugView.TextLinesFilterAndEmpty", CapTests::Flags)
bool FCapTestsDebugViewFilterTest::RunTest(const FString&)
{
	const FCapabilityDebugSnapshot Empty;
	TestEqual(TEXT("an empty snapshot says so"), Join(Texts(CapabilityDebug::MakeTextLines(Empty))), FString(TEXT("Capabilities: no capabilities")));

	FCapabilityDebugSnapshot Snapshot;
	Snapshot.Rows = {MakeRow(TEXT("Hero"), TEXT("Dash")), MakeRow(TEXT("Hero"), TEXT("Sprint"))};
	Snapshot.Filter = TEXT("sprint");
	const TArray<FString> Filtered = Texts(CapabilityDebug::MakeTextLines(Snapshot));
	TestEqual(TEXT("summary, owner, the one row"), Filtered.Num(), 3);
	TestEqual(TEXT("the summary names the filter"), Filtered.IsEmpty() ? FString() : Filtered[0],
		FString(TEXT("Capabilities: 2 rows, 0 active, frame 0, filter \"sprint\" shows 1")));
	TestTrue(TEXT("the row is the match"), Filtered.Num() == 3 && Filtered[2].Contains(TEXT("Sprint")));

	Snapshot.Filter = TEXT("nothing");
	TestEqual(TEXT("no row passes: the summary alone"), CapabilityDebug::MakeTextLines(Snapshot).Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugViewKindsTest, "Capabilities.Core.DebugView.LiveRowsKindsAndColumns", CapTests::Flags)
bool FCapTestsDebugViewKindsTest::RunTest(const FString&)
{
	// One of each kind from a ticked world: the lines carry the snapshot's verdicts, Blockers and Requirements included.
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Stun = Add<UCapProbeA>(Actor);
	Stun->BlockTagWhenActive = Tag(TEXT("CapTest.Move"));
	Stun->bWant = true;
	UCapProbeB* Dash = Add<UCapProbeB>(Actor);
	Dash->Configure(ECapabilityTickGroup::Gameplay, 0, {Tag(TEXT("CapTest.Move.Dash"))});
	Dash->bWant = true;
	UCapProbeC* Fire = Add<UCapProbeC>(Actor);
	Fire->SetRequirements({Tag(TEXT("CapTest.State.Armed"))}, {}, false);
	Fire->bWant = true;
	UCapProbeD* Emote = Add<UCapProbeD>(Actor);
	Emote->SetRequestOnly(true);
	Emote->bUseRequest = true;
	UCapProbeCrumbA* Idle = Add<UCapProbeCrumbA>(Actor);
	FTestWorld::Finish(Actor);
	W.System()->TickCapabilities(Dt);
	W.System()->TickCapabilities(Dt);

	const TArray<FCapabilityDebugTextLine> Lines = CapabilityDebug::MakeTextLines(CapabilityDebug::CollectActor(Actor));
	const FCapabilityDebugTextLine* StunLine = FindLine(Lines, Stun->GetClass()->GetName());
	const FCapabilityDebugTextLine* DashLine = FindLine(Lines, Dash->GetClass()->GetName());
	const FCapabilityDebugTextLine* FireLine = FindLine(Lines, Fire->GetClass()->GetName());
	const FCapabilityDebugTextLine* EmoteLine = FindLine(Lines, Emote->GetClass()->GetName());
	const FCapabilityDebugTextLine* IdleLine = FindLine(Lines, Idle->GetClass()->GetName());
	if (!TestTrue(TEXT("a line per capability"), StunLine && DashLine && FireLine && EmoteLine && IdleLine))
	{
		return false;
	}
	TestTrue(TEXT("the stun is active"), StunLine->Kind == ECapabilityDebugLineKind::Active && StunLine->Text.StartsWith(TEXT("  active  ")));
	TestTrue(TEXT("the dash is blocked"), DashLine->Kind == ECapabilityDebugLineKind::Blocked && DashLine->Text.StartsWith(TEXT("  blocked  ")));
	TestTrue(TEXT("its Blockers column names the tag and the stun"),
		DashLine->Text.Contains(TEXT("blockers=CapTest.Move(") + Stun->GetName() + TEXT(")")));
	TestTrue(TEXT("fire misses its requirement"), FireLine->Kind == ECapabilityDebugLineKind::Unmet &&
		FireLine->Text.Contains(TEXT("requirements=missing:CapTest.State.Armed")));
	TestTrue(TEXT("the emote sleeps"), EmoteLine->Kind == ECapabilityDebugLineKind::Sleeping && EmoteLine->Text.StartsWith(TEXT("  sleeping  ")));
	TestTrue(TEXT("the unwanted one is idle"), IdleLine->Kind == ECapabilityDebugLineKind::Idle && IdleLine->Text.StartsWith(TEXT("  idle  ")));
	TestEqual(TEXT("the summary counts the five"), Lines[0].Text.Left(24), FString(TEXT("Capabilities: 5 rows, 1 ")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugViewCollectActorTest, "Capabilities.Core.DebugView.CollectActorAndTarget", CapTests::Flags)
bool FCapTestsDebugViewCollectActorTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* First = W.Begin();
	Add<UCapProbeA>(First)->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	Add<UCapProbeB>(First)->Configure(ECapabilityTickGroup::Movement, 0, {});
	ACapTestActor* Second = W.Begin();
	Add<UCapProbeC>(Second);
	FTestWorld::Finish(First);
	FTestWorld::Finish(Second);
	W.System()->TickCapabilities(Dt);

	const FCapabilityDebugSnapshot Snapshot = CapabilityDebug::CollectActor(First);
	if (!TestEqual(TEXT("the first actor's two rows only"), Snapshot.Rows.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("in schedule order: Movement first"), Snapshot.Rows[0].ClassName, UCapProbeB::StaticClass()->GetName());
	TestEqual(TEXT("then Gameplay"), Snapshot.Rows[1].ClassName, UCapProbeA::StaticClass()->GetName());
	TestEqual(TEXT("both of that owner"), Snapshot.Rows[1].OwnerName, First->GetName());
	TestEqual(TEXT("the frame of the world"), Snapshot.FrameSerial, W.System()->GetFrameSerial());
	TestEqual(TEXT("rows as Collect has them"), Snapshot.Rows[0].RegisterOrder,
		CapabilityDebug::Collect(W.World).Rows[0].RegisterOrder);

	TestTrue(TEXT("an actor with a component is its own target"), CapabilityDebug::FindDebugTarget(First) == First);
	TestNull(TEXT("no actor, no target"), CapabilityDebug::FindDebugTarget(nullptr));
	AActor* Bare = W.World->SpawnActor<AActor>();
	TestNull(TEXT("an actor without a component has none"), CapabilityDebug::FindDebugTarget(Bare));
	TestTrue(TEXT("and collects no rows"), CapabilityDebug::CollectActor(Bare).Rows.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebugViewShowDebugTest, "Capabilities.Core.DebugView.ShowDebugRegistered", CapTests::Flags)
bool FCapTestsDebugViewShowDebugTest::RunTest(const FString&)
{
	// Outside Shipping and dedicated servers the module hooks `showdebug capabilities` at startup.
	TestTrue(TEXT("showdebug capabilities is hooked into AHUD::OnShowDebugInfo"), CapabilityDebug::IsShowDebugRegistered());
	return true;
}

#if WITH_GAMEPLAY_DEBUGGER_MENU

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebuggerRegisteredTest, "Capabilities.Debugger.CategoryRegistered", CapTests::Flags)
bool FCapTestsDebuggerRegisteredTest::RunTest(const FString&)
{
	bool bFound = false;
	for (const FString& Slot : FGameplayDebuggerAddonManager::GetCurrent().GetSlotNames())
	{
		TArray<FString> Names;
		Slot.ParseIntoArray(Names, TEXT("+"));
		bFound |= Names.Contains(FGameplayDebuggerCategory_Capabilities::CategoryName.ToString());
	}
	TestTrue(TEXT("the Capabilities category has a Gameplay Debugger slot"), bFound);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsDebuggerLinesTest, "Capabilities.Debugger.CategoryLines", CapTests::Flags)
bool FCapTestsDebuggerLinesTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	Add<UCapProbeA>(Actor)->bWant = true;
	FTestWorld::Finish(Actor);
	W.System()->TickCapabilities(Dt);

	TArray<FString> Expected;
	for (const FCapabilityDebugTextLine& Line : CapabilityDebug::MakeTextLines(CapabilityDebug::CollectActor(Actor)))
	{
		Expected.Add(FString::Printf(TEXT("{%s}%s"), CapabilityDebug::GetLineColorName(Line.Kind), *Line.Text));
	}
	const TSharedRef<FGameplayDebuggerCategory> Category = FGameplayDebuggerCategory_Capabilities::MakeInstance();
	Category->CollectData(nullptr, Actor);
	TestEqual(TEXT("the category's lines are the text lines, coloured"), Join(Category->GetReplicatedLinesCopy()), Join(Expected));
	TestTrue(TEXT("with the active row in green"), Expected.Num() == 3 && Expected[2].StartsWith(TEXT("{green}  active  ")));

	const TSharedRef<FGameplayDebuggerCategory> Nothing = FGameplayDebuggerCategory_Capabilities::MakeInstance();
	Nothing->CollectData(nullptr, nullptr);
	TestEqual(TEXT("no actor: one grey note"), Join(Nothing->GetReplicatedLinesCopy()), FString(TEXT("{grey}None has no capability component")));
	return true;
}

#endif

#endif
