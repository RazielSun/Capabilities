// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// Wake sources and same-frame requests (0.6.6). A capability that sleeps between the events its verdict depends on
// (WakeTags, its requirement tags, WakeInputTags, Wake) decides in exactly the frames a polled twin does; a request is
// served in the soonest frame whose slot is still ahead; the runtime switches take effect at the capability's next slot.

#include "CapabilitiesTestWorld.h"

#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

namespace CapWakeTests
{
	FGameplayTag InJump() { return Tag(TEXT("CapTest.Input.Jump")); }
	FGameplayTag InMove() { return Tag(TEXT("CapTest.Input.Move")); }
	FGameplayTag Armed() { return Tag(TEXT("CapTest.State.Armed")); }
	FGameplayTag Health() { return Tag(TEXT("CapTest.State.Health")); }
	FGameplayTag Dead() { return Tag(TEXT("CapTest.State.Health.Dead")); }
	FGameplayTag Busy() { return Tag(TEXT("CapTest.State.Busy")); }
	FGameplayTag Fire() { return Tag(TEXT("CapTest.Action.Fire")); }
	FGameplayTag Move() { return Tag(TEXT("CapTest.Move")); }

	void Press(ACapTestActor* Actor, FGameplayTag Input) { Actor->Input->HandleInputStarted(FInputActionValue(true), Input); }
	void Release(ACapTestActor* Actor, FGameplayTag Input) { Actor->Input->HandleInputStopped(FInputActionValue(false), Input); }

	UCapTestInstigator* NewSource() { return NewObject<UCapTestInstigator>(GetTransientPackage()); }

	FString Serials(const TArray<uint64>& Values)
	{
		FString Out;
		for (const uint64 Value : Values)
		{
			Out += FString::Printf(TEXT("%llu "), Value);
		}
		return Out;
	}

	/** An always-active capability whose TickActive runs a scripted event inside the capability frame. */
	template <typename T>
	T* AddDriver(ACapTestActor* Actor, ECapabilityTickGroup Group, int32 Order)
	{
		T* Driver = Add<T>(Actor);
		Driver->Configure(Group, Order, {});
		Driver->bWant = true;
		return Driver;
	}

	/** Polled and sleeping twins must have the same activation and deactivation frames. */
	void TestTwins(FAutomationTestBase& Test, const TCHAR* What, const UCapProbe* Polled, const UCapProbe* Sleeping)
	{
		Test.TestEqual(FString::Printf(TEXT("%s: activation frames (polled %s)"), What, *Serials(Polled->ActivationSerials)),
			Serials(Sleeping->ActivationSerials), Serials(Polled->ActivationSerials));
		Test.TestEqual(FString::Printf(TEXT("%s: deactivation frames"), What), Serials(Sleeping->DeactivationSerials),
			Serials(Polled->DeactivationSerials));
	}
}

using namespace CapWakeTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapWakeInputEdgeTest, "Capabilities.Core.Wake.InputEdgeSameFrameAsPolling", CapTests::Flags)
bool FCapWakeInputEdgeTest::RunTest(const FString&)
{
	// A press consumer that polls WasActionStarted, and its request-only twin that wakes on the same input's edges.
	FTestWorld W;
	struct FSide
	{
		ACapTestActor* Actor = nullptr;
		UCapProbeA* Driver = nullptr;
		UCapProbeB* Press = nullptr;
	};
	auto Make = [&W](bool bSleeps)
	{
		FSide S;
		S.Actor = W.Begin();
		S.Driver = AddDriver<UCapProbeA>(S.Actor, ECapabilityTickGroup::Input, 0);
		S.Press = Add<UCapProbeB>(S.Actor);
		S.Press->Configure(ECapabilityTickGroup::Gameplay, 0, {Fire()});
		S.Press->ConsumeInputTag = InJump();
		S.Press->bOneShot = true;
		if (bSleeps)
		{
			S.Press->SetRequestOnly(true);
			S.Press->AddWakeInputTag(InJump());
		}
		FTestWorld::Finish(S.Actor);
		return S;
	};
	FSide Polled = Make(false);
	FSide Sleeping = Make(true);
	W.Tick(2);
	TestTrue(TEXT("the request-only twin sleeps before the press"), Sleeping.Press->IsSleeping());
	TestEqual(TEXT("and is never asked"), Sleeping.Press->ShouldActivateCalls, 0);

	// Between frames (Enhanced Input runs in the controller's tick, before the PrePhysics phase).
	Press(Polled.Actor, InJump());
	Press(Sleeping.Actor, InJump());
	W.Tick();
	TestEqual(TEXT("the press activates both"), Sleeping.Press->Activations, 1);
	TestTwins(*this, TEXT("press between frames"), Polled.Press, Sleeping.Press);
	TestEqual(TEXT("asked once, in the edge's frame"), Sleeping.Press->ShouldActivateCalls, 1);
	TestFalse(TEXT("an input wake is no request"), Sleeping.Press->bLastAskWasRequest);
	W.Tick();
	TestTrue(TEXT("asleep again"), Sleeping.Press->IsSleeping());

	// Inside a frame, before the consumer's slot: the edge is stamped for the next frame, and so is the decision.
	for (FSide* S : {&Polled, &Sleeping})
	{
		S->Driver->TickHook = [S]() { Press(S->Actor, InJump()); S->Driver->TickHook = nullptr; };
	}
	W.Tick();
	TestEqual(TEXT("not in the frame the press was made in"), Sleeping.Press->Activations, 1);
	W.Tick();
	TestEqual(TEXT("in the next one"), Sleeping.Press->Activations, 2);
	TestTwins(*this, TEXT("press inside a frame"), Polled.Press, Sleeping.Press);
	TestEqual(TEXT("still asked only in edge frames"), Sleeping.Press->ShouldActivateCalls, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapWakeInputWhileActiveTest, "Capabilities.Core.Wake.InputEdgeWhileActive", CapTests::Flags)
bool FCapWakeInputWhileActiveTest::RunTest(const FString&)
{
	// A press arrives inside a frame while the capability is still active; it ends in its slot that frame, and the
	// polled twin sees the edge in the next frame. The request-only twin must too (the edge is kept while it is active).
	FTestWorld W;
	struct FSide
	{
		ACapTestActor* Actor = nullptr;
		UCapProbeA* Driver = nullptr;
		UCapProbeB* Press = nullptr;
	};
	auto Make = [&W](bool bSleeps)
	{
		FSide S;
		S.Actor = W.Begin();
		S.Driver = AddDriver<UCapProbeA>(S.Actor, ECapabilityTickGroup::Input, 0);
		S.Press = Add<UCapProbeB>(S.Actor);
		S.Press->Configure(ECapabilityTickGroup::Gameplay, 0, {});
		S.Press->ConsumeInputTag = InJump();
		S.Press->bWant = true; // stays active until bWant goes
		if (bSleeps)
		{
			S.Press->SetRequestOnly(true);
			S.Press->AddWakeInputTag(InJump());
		}
		FTestWorld::Finish(S.Actor);
		return S;
	};
	FSide Polled = Make(false);
	FSide Sleeping = Make(true);
	W.Tick();
	Press(Polled.Actor, InJump());
	Press(Sleeping.Actor, InJump());
	W.Tick();
	TestTrue(TEXT("active"), Sleeping.Press->IsActive() && Polled.Press->IsActive());
	for (FSide* S : {&Polled, &Sleeping})
	{
		S->Press->bWant = false; // ends in its slot this frame, ...
		S->Driver->TickHook = [S]() { Press(S->Actor, InJump()); S->Driver->TickHook = nullptr; }; // ... pressed before it
		S->Press->bOneShot = true;
	}
	W.Tick();
	TestFalse(TEXT("ended"), Sleeping.Press->IsActive());
	W.Tick();
	TestEqual(TEXT("the press made while it was active starts it in the edge's frame"), Sleeping.Press->Activations, 2);
	TestTwins(*this, TEXT("press while active"), Polled.Press, Sleeping.Press);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapWakeTagEdgeTest, "Capabilities.Core.Wake.TagEdgeSameFrameAsPolling", CapTests::Flags)
bool FCapWakeTagEdgeTest::RunTest(const FString&)
{
	// Watchers that need a published tag: one published earlier in the frame (seen the same frame), one later (seen the
	// next frame). The sleeping twins wake on their requirement tags' edges.
	FTestWorld W;
	struct FSide
	{
		ACapTestActor* Actor = nullptr;
		UCapProbeA* Early = nullptr;
		UCapProbeB* WatchEarly = nullptr;
		UCapProbeC* WatchLate = nullptr;
		UCapProbeD* Late = nullptr;
	};
	auto Make = [&W](bool bSleeps)
	{
		FSide S;
		S.Actor = W.Begin();
		S.Early = Add<UCapProbeA>(S.Actor);
		S.Early->Configure(ECapabilityTickGroup::Gameplay, 0, {});
		S.Early->PublishTagWhenActive = Armed();
		S.WatchEarly = Add<UCapProbeB>(S.Actor);
		S.WatchEarly->Configure(ECapabilityTickGroup::Gameplay, 1, {});
		S.WatchEarly->SetRequirements({Armed()}, {}, true);
		S.WatchEarly->bWant = true;
		S.WatchLate = Add<UCapProbeC>(S.Actor);
		S.WatchLate->Configure(ECapabilityTickGroup::Gameplay, 1, {});
		S.WatchLate->SetRequirements({Health()}, {}, true); // met by the published child Dead
		S.WatchLate->bWant = true;
		S.Late = Add<UCapProbeD>(S.Actor);
		S.Late->Configure(ECapabilityTickGroup::AfterGameplay, 0, {});
		S.Late->PublishTagWhenActive = Dead();
		if (bSleeps)
		{
			S.WatchEarly->SetSleepsUntilWokenFlag(true);
			S.WatchLate->SetSleepsUntilWokenFlag(true);
		}
		FTestWorld::Finish(S.Actor);
		return S;
	};
	FSide Polled = Make(false);
	FSide Sleeping = Make(true);
	W.Tick(3);
	TestTrue(TEXT("unmet sleepers sleep"), Sleeping.WatchEarly->IsSleeping() && Sleeping.WatchLate->IsSleeping());
	const int32 AskedWhileUnmet = Polled.WatchEarly->ShouldActivateCalls; // 0: requirements fail before the predicate

	Polled.Early->bWant = Sleeping.Early->bWant = true;
	W.Tick();
	TestTrue(TEXT("a tag published earlier in the frame starts the sleeper in that frame"), Sleeping.WatchEarly->IsActive());
	Polled.Late->bWant = Sleeping.Late->bWant = true;
	W.Tick();
	TestFalse(TEXT("a tag published after the slot: not yet"), Sleeping.WatchLate->IsActive());
	W.Tick();
	TestTrue(TEXT("the next frame"), Sleeping.WatchLate->IsActive());
	Polled.Early->bWant = Sleeping.Early->bWant = false;
	Polled.Late->bWant = Sleeping.Late->bWant = false;
	W.Tick(2);
	W.Tick(5);
	TestTrue(TEXT("asleep after the tags went"), Sleeping.WatchEarly->IsSleeping() && Sleeping.WatchLate->IsSleeping());
	TestTwins(*this, TEXT("early publisher"), Polled.WatchEarly, Sleeping.WatchEarly);
	TestTwins(*this, TEXT("late publisher"), Polled.WatchLate, Sleeping.WatchLate);
	TestEqual(TEXT("no predicate call while unmet, polled or not"), AskedWhileUnmet, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapWakeSameFrameRequestTest, "Capabilities.Core.Wake.SameFrameRequest", CapTests::Flags)
bool FCapWakeSameFrameRequestTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* EarlyRequester = AddDriver<UCapProbeA>(Actor, ECapabilityTickGroup::Input, 0);
	UCapProbeB* Ability = Add<UCapProbeB>(Actor);
	Ability->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	Ability->bUseRequest = true;
	Ability->RequestHold = 0.0f; // activates and ends in one update
	Ability->SetRequestOnly(true);
	UCapProbeC* MoveAbility = Add<UCapProbeC>(Actor);
	MoveAbility->Configure(ECapabilityTickGroup::Movement, 0, {});
	MoveAbility->bUseRequest = true;
	MoveAbility->RequestHold = 0.0f;
	MoveAbility->SetRequestOnly(true);
	UCapProbeD* LateRequester = AddDriver<UCapProbeD>(Actor, ECapabilityTickGroup::AfterGameplay, 0);
	FTestWorld::Finish(Actor);
	UCapabilitySystem* System = W.System();
	W.Tick(2);
	TestEqual(TEXT("between frames the soonest frame is the next one"), System->GetSoonestSerialFor(Ability), System->GetFrameSerial() + 1);

	// From a capability earlier in the schedule: served in the same frame.
	EarlyRequester->RequestOnTick = Ability;
	W.Tick();
	EarlyRequester->RequestOnTick = nullptr;
	TestEqual(TEXT("a request made before the slot is served in that frame"), Serials(Ability->ActivationSerials), Serials({System->GetFrameSerial()}));
	TestTrue(TEXT("as a request"), Ability->bLastAskWasRequest);

	// From a capability later in the schedule: its slot ran, the next frame.
	LateRequester->RequestOnTick = Ability;
	W.Tick();
	LateRequester->RequestOnTick = nullptr;
	TestEqual(TEXT("a request after the slot ran: not in that frame"), Ability->Activations, 1);
	W.Tick();
	TestEqual(TEXT("in the next one"), Serials(Ability->ActivationSerials), Serials({System->GetFrameSerial() - 2, System->GetFrameSerial()}));

	// From outside the schedule between its phases (an actor ticking during physics).
	System->TickPhase(ECapabilityPhase::PrePhysics, Dt);
	TestEqual(TEXT("a PostPhysics capability is still ahead"), System->GetSoonestSerialFor(Ability), System->GetFrameSerial());
	TestEqual(TEXT("a PrePhysics one has run"), System->GetSoonestSerialFor(MoveAbility), System->GetFrameSerial() + 1);
	Ability->RequestActivation();
	MoveAbility->RequestActivation();
	System->TickPhase(ECapabilityPhase::PostPhysics, Dt);
	System->TickPhase(ECapabilityPhase::LateUpdate, Dt);
	TestEqual(TEXT("the PostPhysics request is served in that frame"), Ability->Activations, 3);
	TestEqual(TEXT("the PrePhysics one waits"), MoveAbility->Activations, 0);
	W.Tick();
	TestEqual(TEXT("and starts in the next frame"), MoveAbility->Activations, 1);

	// Blocked in its frame, a same-frame request expires like any other.
	EarlyRequester->BlockTagWhenActive = FGameplayTag(); // (unused)
	UCapTestInstigator* Source = NewSource();
	Ability->Configure(ECapabilityTickGroup::Gameplay, 0, {Fire()});
	EarlyRequester->TickHook = [Actor, Source, Ability]()
	{
		Actor->Caps->BlockCapabilities(Fire(), Source);
		Ability->RequestActivation();
	};
	W.Tick();
	EarlyRequester->TickHook = nullptr;
	Actor->Caps->UnblockCapabilities(Fire(), Source);
	W.Tick(3);
	TestEqual(TEXT("blocked in its frame, the request expired"), Ability->Activations, 3);
	TestTrue(TEXT("and the ability sleeps"), Ability->IsSleeping());

	// Unmet in its frame, too.
	Ability->SetRequirements({Armed()}, {}, false);
	EarlyRequester->RequestOnTick = Ability;
	W.Tick();
	EarlyRequester->RequestOnTick = nullptr;
	Actor->Caps->AddActiveTag(Armed(), Source);
	W.Tick(3);
	TestEqual(TEXT("unmet in its frame, the request expired and the publication did not revive it"), Ability->Activations, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapWakeHeldAcrossBlockTest, "Capabilities.Core.Wake.HeldInputAcrossBlock", CapTests::Flags)
bool FCapWakeHeldAcrossBlockTest::RunTest(const FString&)
{
	// A capability active while an input is held. Pressed while blocked, held through the unblock: the polled one and the
	// sleeper (bSleepsUntilWoken keeps polling while blocked) start in the unblock's frame; a request-only one does not
	// (its press frame was blocked and expired), until the next press.
	FTestWorld W;
	auto Make = [&W](int32 Mode)
	{
		ACapTestActor* Actor = W.Begin();
		UCapProbeA* Held = Add<UCapProbeA>(Actor);
		Held->Configure(ECapabilityTickGroup::Movement, 0, {Move()});
		Held->HeldInputTag = InMove();
		Held->SetDeactivateWhenBlocked(true);
		if (Mode > 0)
		{
			Held->AddWakeInputTag(InMove());
			Mode == 1 ? Held->SetSleepsUntilWokenFlag(true) : Held->SetRequestOnly(true);
		}
		FTestWorld::Finish(Actor);
		return Held;
	};
	UCapProbeA* Polled = Make(0);
	UCapProbeA* Sleeper = Make(1);
	UCapProbeA* RequestOnly = Make(2);
	UCapTestInstigator* Source = NewSource();
	W.Tick(2);
	TestTrue(TEXT("idle sleeper sleeps"), Sleeper->IsSleeping() && RequestOnly->IsSleeping());
	for (UCapProbeA* Held : {Polled, Sleeper, RequestOnly})
	{
		Held->GetCapabilityComponent()->BlockCapabilities(Move(), Source);
		Press(CastChecked<ACapTestActor>(Held->GetOwnerActor()), InMove());
	}
	W.Tick(3);
	TestFalse(TEXT("blocked: none starts"), Polled->IsActive() || Sleeper->IsActive() || RequestOnly->IsActive());
	TestFalse(TEXT("the blocked sleeper keeps polling"), Sleeper->IsSleeping());
	for (UCapProbeA* Held : {Polled, Sleeper, RequestOnly})
	{
		Held->GetCapabilityComponent()->UnblockCapabilities(Move(), Source);
	}
	W.Tick();
	TestTrue(TEXT("the polled one starts at the unblock"), Polled->IsActive());
	TestTrue(TEXT("so does the sleeper"), Sleeper->IsActive());
	TestFalse(TEXT("the request-only one does not: held input is no edge"), RequestOnly->IsActive());
	TestTwins(*this, TEXT("held across a block"), Polled, Sleeper);
	// A block while held ends them; its release resumes the polled one and the sleeper again.
	for (UCapProbeA* Held : {Polled, Sleeper, RequestOnly})
	{
		Held->GetCapabilityComponent()->BlockCapabilities(Move(), Source);
	}
	W.Tick(2);
	for (UCapProbeA* Held : {Polled, Sleeper, RequestOnly})
	{
		Held->GetCapabilityComponent()->UnblockCapabilities(Move(), Source);
	}
	W.Tick();
	TestTwins(*this, TEXT("block while held"), Polled, Sleeper);
	TestTrue(TEXT("resumed"), Sleeper->IsActive());
	for (UCapProbeA* Held : {Polled, Sleeper, RequestOnly})
	{
		ACapTestActor* Actor = CastChecked<ACapTestActor>(Held->GetOwnerActor());
		Release(Actor, InMove());
		W.Tick();
		Press(Actor, InMove());
	}
	W.Tick();
	TestTrue(TEXT("a new press starts the request-only one"), RequestOnly->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapWakeRuntimeSwitchTest, "Capabilities.Core.Wake.RuntimeSwitch", CapTests::Flags)
bool FCapWakeRuntimeSwitchTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Driver = AddDriver<UCapProbeA>(Actor, ECapabilityTickGroup::Input, 0);
	UCapProbeB* Probe = Add<UCapProbeB>(Actor);
	Probe->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	FTestWorld::Finish(Actor);
	W.Tick(2);
	TestFalse(TEXT("polled: awake"), Probe->IsSleeping());

	// Request-only on: the next slot reads it and the capability sleeps; bWant alone no longer starts it.
	Probe->SetActivatesOnRequestOnly(true);
	W.Tick();
	TestTrue(TEXT("request-only at runtime: asleep after its next slot"), Probe->IsSleeping());
	const int32 Asked = Probe->ShouldActivateCalls;
	Probe->bWant = true;
	W.Tick(3);
	TestFalse(TEXT("not polled while asleep"), Probe->IsActive());
	TestEqual(TEXT("not asked"), Probe->ShouldActivateCalls, Asked);
	// Off again from inside the frame, before its slot: it polls in that very frame.
	Driver->TickHook = [Probe, Driver]() { Probe->SetActivatesOnRequestOnly(false); Driver->TickHook = nullptr; };
	W.Tick();
	TestTrue(TEXT("request-only off before its slot: polled and started in that frame"), Probe->IsActive());
	Probe->bWant = false;
	W.Tick();

	// Sleeps-until-woken at runtime, then the public Wake.
	Probe->SetSleepsUntilWoken(true);
	W.Tick();
	TestTrue(TEXT("sleeps after an unblocked poll that did not start it"), Probe->IsSleeping());
	Probe->bWant = true;
	W.Tick(2);
	TestFalse(TEXT("state it does not wake on is not seen"), Probe->IsActive());
	Driver->TickHook = [Probe, Driver]() { Probe->Wake(); Driver->TickHook = nullptr; };
	W.Tick();
	TestTrue(TEXT("Wake before its slot: decided in that frame"), Probe->IsActive());
	Probe->bWant = false;
	W.Tick(2);
	TestTrue(TEXT("asleep again"), Probe->IsSleeping());
	Probe->bWant = true;
	Probe->SetSleepsUntilWoken(false);
	W.Tick();
	TestTrue(TEXT("switched off: polls again"), Probe->IsActive());

	// Wake on a request-only capability: one decision, no request.
	Probe->bWant = false;
	Probe->SetActivatesOnRequestOnly(true);
	W.Tick(2);
	TestTrue(TEXT("request-only and idle: asleep"), Probe->IsSleeping());
	const int32 Before = Probe->ShouldActivateCalls;
	Probe->Wake();
	W.Tick();
	TestEqual(TEXT("Wake makes a request-only capability decide once"), Probe->ShouldActivateCalls, Before + 1);
	TestFalse(TEXT("and it is not a request"), Probe->bLastAskWasRequest);
	W.Tick();
	TestTrue(TEXT("then it sleeps"), Probe->IsSleeping());
	TestEqual(TEXT("without being asked again"), Probe->ShouldActivateCalls, Before + 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapWakeSourcesTest, "Capabilities.Core.Wake.Sources", CapTests::Flags)
bool FCapWakeSourcesTest::RunTest(const FString&)
{
	// What wakes a bSleepsUntilWoken capability: WakeTags, a required parent met by a child, an excluded tag going, a
	// query's tags. Nothing else does, and a request-only capability gets no automatic requirement wakes (0.6.2 rule).
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* ByWakeTag = Add<UCapProbeA>(Actor);
	ByWakeTag->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	ByWakeTag->SetSleepsUntilWokenFlag(true);
	ByWakeTag->AddWakeTag(Busy());
	UCapProbeB* ByRequired = Add<UCapProbeB>(Actor);
	ByRequired->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	ByRequired->SetSleepsUntilWokenFlag(true);
	ByRequired->SetRequirements({Health()}, {Armed()}, true);
	ByRequired->bWant = true;
	UCapProbeC* ByQuery = Add<UCapProbeC>(Actor);
	ByQuery->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	ByQuery->SetSleepsUntilWokenFlag(true);
	ByQuery->SetActivationQuery(FGameplayTagQuery::MakeQuery_MatchAllTags(FGameplayTagContainer(Busy())));
	ByQuery->bWant = true;
	UCapProbeD* RequestOnly = Add<UCapProbeD>(Actor);
	RequestOnly->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	RequestOnly->SetRequestOnly(true);
	RequestOnly->SetRequirements({Health()}, {}, false);
	RequestOnly->bWant = true;
	FTestWorld::Finish(Actor);
	UCapTestInstigator* Source = NewSource();
	W.Tick(2);
	TestTrue(TEXT("all asleep"), ByWakeTag->IsSleeping() && ByRequired->IsSleeping() && ByQuery->IsSleeping() && RequestOnly->IsSleeping());

	ByWakeTag->bWant = true; // state it does not wake on
	W.Tick(2);
	TestFalse(TEXT("bWant alone wakes nothing"), ByWakeTag->IsActive());
	Actor->Caps->AddActiveTag(Busy(), Source);
	W.Tick();
	TestTrue(TEXT("a WakeTags edge"), ByWakeTag->IsActive());
	TestTrue(TEXT("a query tag edge"), ByQuery->IsActive());
	Actor->Caps->AddActiveTag(Armed(), Source);
	Actor->Caps->AddActiveTag(Dead(), Source);
	W.Tick();
	TestFalse(TEXT("excluded tag present"), ByRequired->IsActive());
	TestTrue(TEXT("unmet: asleep"), ByRequired->IsSleeping());
	Actor->Caps->RemoveActiveTag(Armed(), Source);
	W.Tick();
	TestTrue(TEXT("the excluded tag going and the required parent met by Dead"), ByRequired->IsActive());
	TestFalse(TEXT("a request-only capability is not woken by its requirements"), RequestOnly->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapWakeEquivalenceTest, "Capabilities.Core.Wake.EquivalenceSoak", CapTests::Flags)
bool FCapWakeEquivalenceTest::RunTest(const FString&)
{
	// 1200 frames of scripted events between frames and inside them (early and late in the schedule): tags published and
	// cleared, blocks, presses and releases. Every sleeping twin must start and stop in the frames its polled twin does.
	FTestWorld W;
	struct FSide
	{
		ACapTestActor* Actor = nullptr;
		UCapProbeA* Early = nullptr;
		UCapProbeF* Late = nullptr;
		UCapProbeB* TagTwin = nullptr;   // needs Armed, refuses Dead; blocked by Fire
		UCapProbeC* PressTwin = nullptr; // a Jump press; request-only twin
		UCapProbeD* HeldTwin = nullptr;  // Move held; blocked by Move
		UCapProbeE* WatchTwin = nullptr; // needs Health (Dead), late in the frame
		UCapTestInstigator* Source = nullptr;
		bool bArmed = false, bDead = false, bFireBlocked = false, bMoveBlocked = false;
	};
	auto Make = [&W](bool bSleeps)
	{
		FSide* S = new FSide;
		S->Actor = W.Begin();
		S->Early = AddDriver<UCapProbeA>(S->Actor, ECapabilityTickGroup::Input, -100);
		S->Late = AddDriver<UCapProbeF>(S->Actor, ECapabilityTickGroup::AfterGameplay, 100);
		S->TagTwin = Add<UCapProbeB>(S->Actor);
		S->TagTwin->Configure(ECapabilityTickGroup::Gameplay, 0, {Fire()});
		S->TagTwin->SetRequirements({Armed()}, {Dead()}, true);
		S->TagTwin->SetDeactivateWhenBlocked(true);
		S->TagTwin->bWant = true;
		S->PressTwin = Add<UCapProbeC>(S->Actor);
		S->PressTwin->Configure(ECapabilityTickGroup::Gameplay, 1, {Fire()});
		S->PressTwin->ConsumeInputTag = InJump();
		S->HeldTwin = Add<UCapProbeD>(S->Actor);
		S->HeldTwin->Configure(ECapabilityTickGroup::Movement, 0, {Move()});
		S->HeldTwin->HeldInputTag = InMove();
		S->HeldTwin->SetDeactivateWhenBlocked(true);
		S->WatchTwin = Add<UCapProbeE>(S->Actor);
		S->WatchTwin->Configure(ECapabilityTickGroup::AfterGameplay, 0, {});
		S->WatchTwin->SetRequirements({Health()}, {}, true);
		S->WatchTwin->bWant = true;
		if (bSleeps)
		{
			S->TagTwin->SetSleepsUntilWokenFlag(true);
			S->PressTwin->SetRequestOnly(true);
			S->PressTwin->AddWakeInputTag(InJump());
			S->HeldTwin->SetSleepsUntilWokenFlag(true);
			S->HeldTwin->AddWakeInputTag(InMove());
			S->WatchTwin->SetSleepsUntilWokenFlag(true);
		}
		S->Source = NewSource();
		FTestWorld::Finish(S->Actor);
		return TUniquePtr<FSide>(S);
	};
	TUniquePtr<FSide> Polled = Make(false);
	TUniquePtr<FSide> Sleeping = Make(true);

	auto Hash = [](uint32 X)
	{
		X ^= X >> 16; X *= 0x7feb352dU; X ^= X >> 15; X *= 0x846ca68bU; X ^= X >> 16;
		return X;
	};
	auto Events = [Hash](FSide& S, uint32 Frame, uint32 Stage)
	{
		const uint32 H = Hash(Frame * 4 + Stage + 1);
		UCapabilityComponent* Caps = S.Actor->Caps;
		if (H % 7 == 0)
		{
			S.bArmed = !S.bArmed;
			S.bArmed ? Caps->AddActiveTag(Armed(), S.Source) : Caps->RemoveActiveTag(Armed(), S.Source);
		}
		if ((H >> 3) % 11 == 0)
		{
			S.bDead = !S.bDead;
			S.bDead ? Caps->AddActiveTag(Dead(), S.Source) : Caps->RemoveActiveTag(Dead(), S.Source);
		}
		switch ((H >> 7) % 5)
		{
		case 0: Press(S.Actor, InJump()); break;
		case 1: Release(S.Actor, InJump()); break;
		default: break;
		}
		switch ((H >> 11) % 6)
		{
		case 0: Press(S.Actor, InMove()); break;
		case 1: Release(S.Actor, InMove()); break;
		default: break;
		}
		if ((H >> 15) % 9 == 0)
		{
			S.bFireBlocked = !S.bFireBlocked;
			S.bFireBlocked ? Caps->BlockCapabilities(Fire(), S.Source) : Caps->UnblockCapabilities(Fire(), S.Source);
		}
		if ((H >> 19) % 13 == 0)
		{
			S.bMoveBlocked = !S.bMoveBlocked;
			S.bMoveBlocked ? Caps->BlockCapabilities(Move(), S.Source) : Caps->UnblockCapabilities(Move(), S.Source);
		}
		if ((H >> 23) % 4 == 0)
		{
			S.PressTwin->bWant = !S.PressTwin->bWant;
		}
	};
	uint32 Frame = 0;
	for (FSide* S : {Polled.Get(), Sleeping.Get()})
	{
		S->Early->TickHook = [S, &Frame, Events]() { Events(*S, Frame, 1); };
		S->Late->TickHook = [S, &Frame, Events]() { Events(*S, Frame, 2); };
	}
	int32 SleepingFrames = 0;
	for (Frame = 0; Frame < 1200; ++Frame)
	{
		Events(*Polled, Frame, 0);
		Events(*Sleeping, Frame, 0);
		W.Tick();
		SleepingFrames += Sleeping->TagTwin->IsSleeping() + Sleeping->PressTwin->IsSleeping() + Sleeping->HeldTwin->IsSleeping()
			+ Sleeping->WatchTwin->IsSleeping();
	}
	for (FSide* S : {Polled.Get(), Sleeping.Get()})
	{
		S->Early->TickHook = nullptr;
		S->Late->TickHook = nullptr;
	}
	TestTwins(*this, TEXT("tag twin (requirements, blocks)"), Polled->TagTwin, Sleeping->TagTwin);
	TestTwins(*this, TEXT("press twin (request-only, input edges)"), Polled->PressTwin, Sleeping->PressTwin);
	TestTwins(*this, TEXT("held twin (sleeper, input edges, blocks)"), Polled->HeldTwin, Sleeping->HeldTwin);
	TestTwins(*this, TEXT("watch twin (late in the frame)"), Polled->WatchTwin, Sleeping->WatchTwin);
	TestTrue(TEXT("every twin activated a few times"), Polled->TagTwin->Activations > 5 && Polled->PressTwin->Activations > 5
		&& Polled->HeldTwin->Activations > 5 && Polled->WatchTwin->Activations > 5);
	const int32 PolledAsks = Polled->TagTwin->ShouldActivateCalls + Polled->PressTwin->ShouldActivateCalls
		+ Polled->HeldTwin->ShouldActivateCalls + Polled->WatchTwin->ShouldActivateCalls;
	const int32 SleepingAsks = Sleeping->TagTwin->ShouldActivateCalls + Sleeping->PressTwin->ShouldActivateCalls
		+ Sleeping->HeldTwin->ShouldActivateCalls + Sleeping->WatchTwin->ShouldActivateCalls;
	AddInfo(FString::Printf(TEXT("ShouldActivate calls: polled %d, sleeping %d; sleeping twin-frames %d of %d"), PolledAsks,
		SleepingAsks, SleepingFrames, 4 * 1200));
	TestTrue(TEXT("the sleeping twins slept"), SleepingFrames > 1200);
	TestTrue(TEXT("and were asked less"), SleepingAsks < PolledAsks);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapWakeRemovalTest, "Capabilities.Core.Wake.RemovedCapabilityIsNotWoken", CapTests::Flags)
bool FCapWakeRemovalTest::RunTest(const FString&)
{
	// The wake index follows the composition: a removed capability's tags and inputs wake nothing, an added one's do.
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Sleeper = Add<UCapProbeA>(Actor);
	Sleeper->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	Sleeper->SetSleepsUntilWokenFlag(true);
	Sleeper->AddWakeTag(Busy());
	Sleeper->AddWakeInputTag(InJump());
	FTestWorld::Finish(Actor);
	UCapTestInstigator* Source = NewSource();
	W.Tick(2);
	Actor->Caps->RemoveCapability(Sleeper);
	Actor->Caps->AddActiveTag(Busy(), Source);
	Press(Actor, InJump());
	W.Tick(2);
	TestEqual(TEXT("a removed capability is never asked again"), Sleeper->ShouldActivateCalls, 1);
	UCapProbeB* Added = Add<UCapProbeB>(Actor);
	Added->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	Added->SetSleepsUntilWokenFlag(true);
	Added->AddWakeTag(Busy());
	W.Tick(2);
	TestTrue(TEXT("a runtime add sleeps"), Added->IsSleeping());
	Added->bWant = true;
	Actor->Caps->RemoveActiveTag(Busy(), Source);
	W.Tick();
	TestTrue(TEXT("and wakes on its tags"), Added->IsActive());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
