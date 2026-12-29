// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// Characterization tests + micro-benchmark for the Capabilities plugin.
// Every test drives UCapabilitySystem::TickCapabilities directly on a throwaway Game world.

#include "CapabilitiesTestWorld.h"
#include "CapabilitiesPerfSections.h"

#include "Capabilities/CapabilityDebug.h"
#include "Capabilities/CapabilityCrumbTrail.h"
#include "Capabilities/CapabilityMovementTrail.h"
#include "Capabilities/CapabilityServerRelay.h"
#include "Capabilities/CapabilitySystem.h"
#include "Capabilities/CapabilityTagClaims.h"
#include "Capabilities/CapabilityTypes.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayTagsManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Math/RandomStream.h"
#include "Misc/Paths.h"
#include "UObject/UObjectIterator.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS


using namespace CapTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsOrderTest, "Capabilities.Core.Order", CapTests::Flags)
bool FCapTestsOrderTest::RunTest(const FString&)
{
	FTestWorld W;
	TestNotNull(TEXT("system exists for Game world"), W.System());
	TArray<FString> Log;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* A = Add<UCapProbeA>(Actor);
	UCapProbeB* B = Add<UCapProbeB>(Actor);
	UCapProbeC* C = Add<UCapProbeC>(Actor);
	UCapProbeD* D = Add<UCapProbeD>(Actor);
	A->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	B->Configure(ECapabilityTickGroup::Movement, 5, {});
	C->Configure(ECapabilityTickGroup::Movement, 1, {});
	D->Configure(ECapabilityTickGroup::Input, 0, {});
	for (UCapProbe* P : TArray<UCapProbe*>{A, B, C, D})
	{
		P->bWant = true;
		P->OrderLog = &Log;
	}
	FTestWorld::Finish(Actor);
	W.Tick();
	TestEqual(TEXT("schedule order"), FString::Join(Log, TEXT(",")), FString(TEXT("CapProbeD,CapProbeC,CapProbeB,CapProbeA")));
	TestEqual(TEXT("activated once"), A->Activations, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsBlockingTest, "Capabilities.Core.Blocking", CapTests::Flags)
bool FCapTestsBlockingTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Dash = Add<UCapProbeA>(Actor);
	UCapProbeB* Stun = Add<UCapProbeB>(Actor);
	Dash->Configure(ECapabilityTickGroup::Movement, 0, {Tag(TEXT("CapTest.Move.Dash"))});
	Stun->Configure(ECapabilityTickGroup::Input, 0, {Tag(TEXT("CapTest.State.Busy"))});
	Stun->BlockTagWhenActive = Tag(TEXT("CapTest.Move")); // parent tag blocks child
	FTestWorld::Finish(Actor);

	Stun->bWant = true;
	Dash->bWant = true;
	W.Tick();
	TestTrue(TEXT("blocker active"), Stun->IsActive());
	TestFalse(TEXT("parent blocker vetoes child-tagged activation"), Dash->IsActive());
	TestFalse(TEXT("CouldActivate reports veto"), Dash->CouldActivate());

	Stun->bWant = false;
	W.Tick();
	TestFalse(TEXT("blocker released"), Stun->IsActive());
	TestTrue(TEXT("activates once unblocked (same frame, later group)"), Dash->IsActive());

	Stun->bWant = true;
	W.Tick();
	const bool bStillActive = Dash->IsActive();
	AddInfo(FString::Printf(TEXT("SEMANTICS: blocking an ACTIVE capability -> still active=%d, IsBlockedNow=%d"), bStillActive, Dash->ProbeBlockedNow()));
	TestTrue(TEXT("characterization: block does not deactivate an active capability"), bStillActive);

	const int32 InputsBefore = Dash->Inputs;
	Actor->Caps->RouteInput(Tag(TEXT("CapTest.Input.Jump")), FInputActionValue(true));
	AddInfo(FString::Printf(TEXT("SEMANTICS: active-but-blocked capability receives routed input=%d"), Dash->Inputs > InputsBefore));
	// Contract: a blocker withholds routed input from an active capability too.
	TestEqual(TEXT("an active capability gets no routed input while blocked"), Dash->Inputs, InputsBefore);

	Actor->Destroy();
	TestEqual(TEXT("EndPlay deactivates"), Dash->Deactivations, Dash->Activations);
	TestEqual(TEXT("EndPlay deactivates blocker"), Stun->Deactivations, Stun->Activations);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequestTest, "Capabilities.Core.Request", CapTests::Flags)
bool FCapTestsRequestTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* A = Add<UCapProbeA>(Actor);
	A->Configure(ECapabilityTickGroup::Gameplay, 0, {Tag(TEXT("CapTest.Action.Fire"))});
	A->bUseRequest = true;
	UCapProbeB* Blocker = Add<UCapProbeB>(Actor);
	Blocker->Configure(ECapabilityTickGroup::Input, 0, {});
	FTestWorld::Finish(Actor);
	W.Tick();

	TestTrue(TEXT("request existing class"), Actor->Caps->RequestCapability<UCapProbeA>());
	AddExpectedMessage(TEXT("Cannot request missing capability"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("request missing class fails"), Actor->Caps->RequestCapability<UCapProbeC>());
	W.Tick();
	TestTrue(TEXT("requested capability activates on next schedule tick"), A->IsActive());

	// A request made while blocked is not buffered.
	FTestWorld W2;
	ACapTestActor* Actor2 = W2.Begin();
	UCapProbeA* A2 = Add<UCapProbeA>(Actor2);
	A2->Configure(ECapabilityTickGroup::Gameplay, 0, {Tag(TEXT("CapTest.Action.Fire"))});
	A2->bUseRequest = true;
	FTestWorld::Finish(Actor2);
	UObject* Instigator = Actor2;
	Actor2->Caps->BlockCapabilities(Tag(TEXT("CapTest.Action")), Instigator);
	Actor2->Caps->RequestCapability<UCapProbeA>();
	W2.Tick();
	Actor2->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Action")), Instigator);
	W2.Tick();
	AddInfo(FString::Printf(TEXT("SEMANTICS: request made while blocked survives unblock=%d"), A2->IsActive()));
	TestFalse(TEXT("characterization: blocked request is dropped, not queued"), A2->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsInputTest, "Capabilities.Core.Input", CapTests::Flags)
bool FCapTestsInputTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	Add<UCapProbeA>(Actor);
	FTestWorld::Finish(Actor);
	W.Tick();
	const FGameplayTag Jump = Tag(TEXT("CapTest.Input.Jump"));
	UCapabilityInputComponent* In = Actor->Input;
	In->RecordStarted(Jump, FInputActionValue(true));
	TestFalse(TEXT("started edge invisible before the next schedule tick"), In->WasActionStarted(Jump));
	W.Tick();
	TestTrue(TEXT("started edge visible for the tick"), In->WasActionStarted(Jump));
	TestTrue(TEXT("first consume wins"), In->ConsumeAction(Jump, Actor));
	TestFalse(TEXT("second consume loses"), In->ConsumeAction(Jump, Actor));
	TestFalse(TEXT("consumed edge hidden"), In->WasActionStarted(Jump));
	TestTrue(TEXT("still held"), In->IsActioning(Jump));
	W.Tick();
	TestFalse(TEXT("edge lasts one tick"), In->WasActionStarted(Jump));
	In->RecordStopped(Jump, FInputActionValue(false));
	W.Tick();
	TestTrue(TEXT("stopped edge"), In->WasActionStopped(Jump));
	TestFalse(TEXT("released"), In->IsActioning(Jump));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsInputRemovalTest, "Capabilities.Core.InputRemoval", CapTests::Flags)
bool FCapTestsInputRemovalTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* A = Add<UCapProbeA>(Actor);
	UCapProbeB* B = Add<UCapProbeB>(Actor);
	FTestWorld::Finish(Actor);
	W.Tick();
	A->RemoveOnInput = UCapProbeB::StaticClass();
	Actor->Caps->RouteInput(Tag(TEXT("CapTest.Input.Jump")), FInputActionValue(true));
	TestEqual(TEXT("first handler ran"), A->Inputs, 1);
	TestEqual(TEXT("capability removed by an earlier handler gets no input"), B->Inputs, 0);
	TestNull(TEXT("removed"), Actor->Caps->FindCapability<UCapProbeB>());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsComponentsDuringPruneTest, "Capabilities.Core.ComponentsChangeDuringPrune", CapTests::Flags)
bool FCapTestsComponentsDuringPruneTest::RunTest(const FString&)
{
	// User code reached from the system's component loops (here OnActiveTagChanged from claim pruning) spawns and
	// destroys actors with capability components: the registrations must not touch the set being iterated.
	FTestWorld W;
	ACapTestActor* Watcher = W.Begin();
	FTestWorld::Finish(Watcher);
	ACapTestActor* Victim = W.Begin();
	FTestWorld::Finish(Victim);
	TArray<ACapTestActor*> Spawned;
	UCapTestInstigator* Temp = NewObject<UCapTestInstigator>(GetTransientPackage());
	const FGameplayTag Published = Tag(TEXT("CapTest.Move"));
	Watcher->Caps->AddActiveTag(Published, Temp);
	Watcher->Caps->OnActiveTagChanged.AddLambda([&](FGameplayTag Changed, bool bActive) {
		if (bActive)
		{
			return;
		}
		for (int32 Index = 0; Index < 8; ++Index)
		{
			ACapTestActor* Actor = W.Begin();
			UCapProbeA* Probe = Add<UCapProbeA>(Actor);
			Probe->bWant = true;
			FTestWorld::Finish(Actor);
			Spawned.Add(Actor);
		}
		Victim->Destroy();
	});
	W.Tick();
	Temp->MarkAsGarbage();
	// The prune warns, naming the instigator; its object number depends on what ran before in this editor.
	AddExpectedMessagePlain(TEXT("Pruned stale active tag claim from"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	W.Tick(); // PrePhysics prunes the stale claim -> broadcast -> spawn/destroy inside the loop
	TestEqual(TEXT("handler ran once"), Spawned.Num(), 8);
	TestFalse(TEXT("tag cleared"), Watcher->Caps->HasActiveTag(Published));
	W.Tick(2);
	int32 Active = 0;
	for (ACapTestActor* Actor : Spawned)
	{
		const UCapProbeA* Probe = Actor->Caps->FindCapability<UCapProbeA>();
		Active += (Probe && Probe->IsActive()) ? 1 : 0;
	}
	TestEqual(TEXT("components registered during the loop are scheduled afterwards"), Active, 8);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsNetWireTest, "Capabilities.Core.NetWire", CapTests::Flags)
bool FCapTestsNetWireTest::RunTest(const FString&)
{
	TestTrue(TEXT("epoch 2 newer than 1"), IsNewerCapabilityEpoch(2, 1));
	TestFalse(TEXT("equal is not newer"), IsNewerCapabilityEpoch(7, 7));
	TestTrue(TEXT("wrap: 1 newer than 65535"), IsNewerCapabilityEpoch(1, 65535));
	TestFalse(TEXT("wrap: 65535 older than 1"), IsNewerCapabilityEpoch(65535, 1));

	// Batch round trip (no payloads: FInstancedStruct needs a live package map). Covers sequential and gapped seqs,
	// time offsets of both signs, repeated names (back references), a non-ANSI name and a hardcoded name.
	FCapabilityCrumbBatch Out;
	Out.Epoch = 65535;
	Out.PrevSeq = 122;
	const double Base = 98765.4321;
	auto Add = [&Out](uint32 Seq, ECapabilityCrumbKind Kind, uint32 Id, double Time, FName Name, FGameplayTag CrumbTag) {
		FCapabilityCrumb& C = Out.Crumbs.AddDefaulted_GetRef();
		C.Seq = Seq;
		C.Kind = Kind;
		C.CapabilityId = Id;
		C.ControlTime = Time;
		C.Name = Name;
		C.Tag = CrumbTag;
	};
	Add(123, ECapabilityCrumbKind::Activate, 0xDEADBEEF, Base, NAME_None, FGameplayTag());
	Add(124, ECapabilityCrumbKind::Event, 0xDEADBEEF, Base + 0.0123, TEXT("Wave"), FGameplayTag());
	Add(125, ECapabilityCrumbKind::Event, 0xDEADBEEF, Base + 0.0246, TEXT("Wave"), FGameplayTag());
	Add(130, ECapabilityCrumbKind::Event, 0x12345678, Base - 0.5, FName(TEXT("Wave"), 7), FGameplayTag());
	Add(131, ECapabilityCrumbKind::Event, 0x12345678, Base + 2.0, FName(TEXT("\u0412\u0437\u043C\u0430\u0445")), FGameplayTag());
	Add(132, ECapabilityCrumbKind::Event, 0x12345678, Base + 2.0, NAME_Actor, FGameplayTag());
	// Tags need a live package map to read back unless the project uses fast tag replication: covered by the net runs.
	Add(133, ECapabilityCrumbKind::Block, 0, Base + 3.0, TEXT("Stun"), FGameplayTag());
	Add(134, ECapabilityCrumbKind::Unblock, 0, Base + 3.0, TEXT("Stun"), FGameplayTag());
	FBitWriter Writer(0, true);
	bool bOk = false;
	Out.NetSerialize(Writer, nullptr, bOk);
	TestTrue(TEXT("write ok"), bOk);
	TestEqual(TEXT("MeasureWireBits matches the written size"), Out.MeasureWireBits(), static_cast<int32>(Writer.GetNumBits()));
	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FCapabilityCrumbBatch In;
	In.NetSerialize(Reader, nullptr, bOk);
	TestTrue(TEXT("read ok"), bOk && !Reader.IsError());
	TestEqual(TEXT("epoch"), In.Epoch, Out.Epoch);
	TestEqual(TEXT("prev seq"), In.PrevSeq, Out.PrevSeq);
	if (TestEqual(TEXT("count"), In.Crumbs.Num(), Out.Crumbs.Num()))
	{
		for (int32 I = 0; I < Out.Crumbs.Num(); ++I)
		{
			const FCapabilityCrumb& A = Out.Crumbs[I];
			const FCapabilityCrumb& B = In.Crumbs[I];
			const FString At = FString::Printf(TEXT("crumb %d"), I);
			TestEqual(At + TEXT(" seq"), B.Seq, A.Seq);
			TestTrue(At + TEXT(" kind"), B.Kind == A.Kind);
			TestEqual(At + TEXT(" id"), B.CapabilityId, A.CapabilityId);
			TestTrue(At + TEXT(" time within 0.05 ms"), FMath::Abs(B.ControlTime - A.ControlTime) <= 0.00005);
			TestEqual(At + TEXT(" name"), B.Name, A.Name);
			TestEqual(At + TEXT(" tag"), B.Tag, A.Tag);
			TestFalse(At + TEXT(" no payload"), B.Payload.IsValid());
		}
	}
	// Indexed batch: compact capability ids travel as WireIndex and come back unresolved (the component resolves them).
	FCapabilityCrumbBatch Indexed = Out;
	Indexed.bIndexed = true;
	Indexed.CompositionHash = 0xBEEF;
	for (FCapabilityCrumb& C : Indexed.Crumbs)
	{
		C.WireIndex = C.CapabilityId ? static_cast<uint16>(1 + (C.CapabilityId & 7)) : 0;
	}
	FBitWriter IndexedWriter(0, true);
	Indexed.NetSerialize(IndexedWriter, nullptr, bOk);
	TestTrue(TEXT("indexed batch is smaller"), IndexedWriter.GetNumBits() < Writer.GetNumBits());
	FBitReader IndexedReader(IndexedWriter.GetData(), IndexedWriter.GetNumBits());
	FCapabilityCrumbBatch IndexedIn;
	IndexedIn.NetSerialize(IndexedReader, nullptr, bOk);
	TestTrue(TEXT("indexed read ok"), bOk && IndexedIn.bIndexed && IndexedIn.CompositionHash == 0xBEEF && IndexedIn.Crumbs.Num() == Indexed.Crumbs.Num());
	bool bIndicesMatch = true;
	for (int32 I = 0; I < Indexed.Crumbs.Num() && I < IndexedIn.Crumbs.Num(); ++I)
	{
		bIndicesMatch &= IndexedIn.Crumbs[I].WireIndex == Indexed.Crumbs[I].WireIndex && IndexedIn.Crumbs[I].CapabilityId == 0;
	}
	TestTrue(TEXT("wire indices round trip, ids left for the component"), bIndicesMatch);

	FCapabilityCrumbBatch Empty;
	Empty.Epoch = 9;
	FBitWriter EmptyWriter(0, true);
	Empty.NetSerialize(EmptyWriter, nullptr, bOk);
	FBitReader EmptyReader(EmptyWriter.GetData(), EmptyWriter.GetNumBits());
	FCapabilityCrumbBatch EmptyIn;
	EmptyIn.NetSerialize(EmptyReader, nullptr, bOk);
	TestTrue(TEXT("empty batch round trip"), bOk && EmptyIn.Epoch == 9 && EmptyIn.Crumbs.IsEmpty());
	TestTrue(TEXT("kind max covers every kind"), static_cast<uint8>(ECapabilityCrumbKind::Unblock) == CapabilityCrumbKindMax);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsMutationTest, "Capabilities.Core.MutationDuringTick", CapTests::Flags)
bool FCapTestsMutationTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Remover = Add<UCapProbeA>(Actor);
	UCapProbeB* Victim = Add<UCapProbeB>(Actor);
	Remover->Configure(ECapabilityTickGroup::Input, 0, {});
	Victim->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	Remover->bWant = true;
	Victim->bWant = true;
	FTestWorld::Finish(Actor);
	Remover->RemoveOnTick = UCapProbeB::StaticClass();
	W.Tick();
	TestEqual(TEXT("victim removed before its slot never ticks"), Victim->Ticks, 0);
	TestNull(TEXT("victim gone from composition"), Actor->Caps->FindCapability<UCapProbeB>());
	W.Tick();
	TestEqual(TEXT("schedule keeps running"), Remover->Ticks, 2);

	// Adding mid-tick lands in the next frame.
	UCapProbeC* Late = Add<UCapProbeC>(Actor);
	Late->bWant = true;
	W.Tick();
	TestTrue(TEXT("late add activates"), Late->IsActive());

	// Exact-class lookup.
	TestNotNull(TEXT("FindCapability falls back to a subclass when the exact class is absent"), Actor->Caps->FindCapability<UCapProbe>());
	TestTrue(TEXT("characterization: duplicate class returns existing instance"),
		Actor->Caps->AddCapability(UCapProbeC::StaticClass()) == Late);

	// Stale instigator pruning: a blocker whose instigator dies is cleared next frame.
	UObject* Temp = NewObject<UCapProbeD>(GetTransientPackage());
	Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.State.Busy")), Temp);
	TestTrue(TEXT("blocked"), Actor->Caps->IsBlocked(Tag(TEXT("CapTest.State.Busy"))));
	Temp->MarkAsGarbage();
	AddExpectedMessage(TEXT("Pruned stale blocker claim"), EAutomationExpectedErrorFlags::Contains, 1);
	W.Tick();
	TestFalse(TEXT("stale blocker pruned"), Actor->Caps->IsBlocked(Tag(TEXT("CapTest.State.Busy"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsBlockDeactivatesTest, "Capabilities.Core.BlockDeactivates", CapTests::Flags)
bool FCapTestsBlockDeactivatesTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Dash = Add<UCapProbeA>(Actor);
	Dash->Configure(ECapabilityTickGroup::Movement, 0, {Tag(TEXT("CapTest.Move.Dash"))});
	Dash->SetDeactivateWhenBlocked(true);
	Dash->bWant = true;
	FTestWorld::Finish(Actor);
	W.Tick();
	TestTrue(TEXT("active"), Dash->IsActive());
	Actor->Caps->NetBlockCapabilities(Tag(TEXT("CapTest.Move")), TEXT("Stun"));
	W.Tick();
	TestFalse(TEXT("bDeactivateWhenBlocked stops an active capability"), Dash->IsActive());
	TestTrue(TEXT("deactivation params report the block"), Dash->LastDeactivationBlocked());
	Actor->Caps->NetUnblockCapabilities(Tag(TEXT("CapTest.Move")), TEXT("Stun"));
	W.Tick();
	TestTrue(TEXT("reactivates after a keyed unblock"), Dash->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsParamsTest, "Capabilities.Core.ParamsAndEvents", CapTests::Flags)
bool FCapTestsParamsTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* A = Add<UCapProbeA>(Actor);
	A->SetNetMode(ECapabilityNetMode::Crumb); // offline a crumb capability decides locally
	A->PayloadToSend = 42;
	A->bWant = true;
	FTestWorld::Finish(Actor);
	TestFalse(TEXT("offline actor is not networked"), Actor->Caps->IsNetworked());
	TestTrue(TEXT("offline machine has control"), Actor->Caps->HasControl());
	W.Tick();
	TestEqual(TEXT("OnActivated sees PreActivation payload"), A->ReceivedPayload, 42);
	A->FireEvent(7);
	TestEqual(TEXT("offline CrumbEvent runs immediately"), A->EventsReceived, 1);
	TestEqual(TEXT("event payload"), A->LastEventValue, 7);
	TestNotEqual(TEXT("stable net id assigned"), A->GetNetId(), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsPhaseTest, "Capabilities.Core.Phases", CapTests::Flags)
bool FCapTestsPhaseTest::RunTest(const FString&)
{
	TestEqual(TEXT("Input -> PrePhysics"), GetCapabilityPhase(ECapabilityTickGroup::Input), ECapabilityPhase::PrePhysics);
	TestEqual(TEXT("ActionMovement -> PrePhysics"), GetCapabilityPhase(ECapabilityTickGroup::ActionMovement), ECapabilityPhase::PrePhysics);
	TestEqual(TEXT("LastMovement -> PostPhysics"), GetCapabilityPhase(ECapabilityTickGroup::LastMovement), ECapabilityPhase::PostPhysics);
	TestEqual(TEXT("Gameplay -> PostPhysics"), GetCapabilityPhase(ECapabilityTickGroup::Gameplay), ECapabilityPhase::PostPhysics);
	TestEqual(TEXT("AfterGameplay -> LateUpdate"), GetCapabilityPhase(ECapabilityTickGroup::AfterGameplay), ECapabilityPhase::LateUpdate);

	// Phase-by-phase ticking runs each slice once, in order.
	FTestWorld W;
	TArray<FString> Log;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Late = Add<UCapProbeA>(Actor);
	UCapProbeB* Early = Add<UCapProbeB>(Actor);
	UCapProbeC* Mid = Add<UCapProbeC>(Actor);
	Late->Configure(ECapabilityTickGroup::AfterGameplay, 0, {});
	Early->Configure(ECapabilityTickGroup::Input, 0, {});
	Mid->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	for (UCapProbe* P : TArray<UCapProbe*>{Late, Early, Mid})
	{
		P->bWant = true;
		P->OrderLog = &Log;
	}
	FTestWorld::Finish(Actor);
	W.System()->TickPhase(ECapabilityPhase::PrePhysics, Dt);
	TestEqual(TEXT("only PrePhysics slice"), FString::Join(Log, TEXT(",")), FString(TEXT("CapProbeB")));
	W.System()->TickPhase(ECapabilityPhase::PostPhysics, Dt);
	W.System()->TickPhase(ECapabilityPhase::LateUpdate, Dt);
	TestEqual(TEXT("all slices in order"), FString::Join(Log, TEXT(",")), FString(TEXT("CapProbeB,CapProbeC,CapProbeA")));
	TestTrue(TEXT("schedule stats counted the frame"), W.System()->GetStats().Frames >= 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsSleepTest, "Capabilities.Core.Sleep", CapTests::Flags)
bool FCapTestsSleepTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Ability = Add<UCapProbeA>(Actor);
	UCapProbeB* Always = Add<UCapProbeB>(Actor);
	Ability->Configure(ECapabilityTickGroup::Gameplay, 0, {Tag(TEXT("CapTest.Action.Fire"))});
	Ability->bUseRequest = true;
	Ability->RequestHold = 3 * Dt - 0.001f;
	Ability->SetRequestOnly(true);
	Always->Configure(ECapabilityTickGroup::Input, 0, {});
	Always->bWant = true;
	FTestWorld::Finish(Actor);
	W.Tick(2);
	TestTrue(TEXT("idle request-only capability sleeps"), Ability->IsSleeping());
	TestEqual(TEXT("only the active capability stays on the schedule"), W.System()->CountAwake(), 1);
	const int32 PolledWhileAwake = Ability->ShouldActivateCalls;
	W.Tick(10);
	TestEqual(TEXT("a sleeping capability is never polled"), Ability->ShouldActivateCalls, PolledWhileAwake);
	TestTrue(TEXT("idle time keeps counting while asleep"), FMath::IsNearlyEqual(Ability->GetDeactiveDuration(), 12 * Dt, 1.0e-4f));

	Ability->RequestActivation();
	TestFalse(TEXT("a request wakes it"), Ability->IsSleeping());
	W.Tick();
	TestTrue(TEXT("activates in the requested frame"), Ability->IsActive());
	TestEqual(TEXT("one activation"), Ability->Activations, 1);
	W.Tick(2);
	TestTrue(TEXT("ticks while active"), Ability->Ticks >= 2);
	W.Tick(2);
	TestFalse(TEXT("deactivated after its hold"), Ability->IsActive());
	TestTrue(TEXT("asleep again once idle"), Ability->IsSleeping());

	// The wake frame is counted once: DeactiveDuration stays exact across sleep, wake and the woken frame's own slot.
	W.Tick(5);
	const float Before = Ability->GetDeactiveDuration();
	Ability->RequestActivation();
	Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Action")), Actor);
	W.Tick();
	TestFalse(TEXT("a blocked request is dropped (0.3 semantics)"), Ability->IsActive());
	TestTrue(TEXT("and the capability sleeps again"), Ability->IsSleeping());
	TestTrue(TEXT("idle time exact across a wake"), FMath::IsNearlyEqual(Ability->GetDeactiveDuration(), Before + Dt, 1.0e-4f));
	Actor->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Action")), Actor);

	// Removing a sleeping capability is clean, and the schedule compacts.
	Actor->Caps->RemoveCapability(Ability);
	W.Tick();
	TestEqual(TEXT("schedule holds the remaining capability"), W.System()->GetScheduledCapabilities().Num(), 1);
	TestEqual(TEXT("which is awake"), W.System()->CountAwake(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsPollIntervalTest, "Capabilities.Core.PollInterval.SixFrames", CapTests::Flags)
bool FCapTestsPollIntervalTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Slow = Add<UCapProbeA>(Actor);
	Slow->SetPollInterval(0.1f); // every 6th frame at 60 Hz
	FTestWorld::Finish(Actor);
	W.Tick(60);
	AddInfo(FString::Printf(TEXT("ShouldActivate calls in 60 frames with a 0.1 s interval: %d"), Slow->ShouldActivateCalls));
	// 0.6.7: whole frames. The first slot polls, then frames 6, 12, ... 60 (the first component's phase is 0).
	TestEqual(TEXT("polled in its first frame and then every 6th"), Slow->ShouldActivateCalls, 11);
	Slow->bWant = true;
	W.Tick(6);
	TestTrue(TEXT("still activates within one interval"), Slow->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsTagClaimsTest, "Capabilities.Core.TagClaims", CapTests::Flags)
bool FCapTestsTagClaimsTest::RunTest(const FString&)
{
	UCapTestInstigator* A = NewObject<UCapTestInstigator>(GetTransientPackage());
	UCapTestInstigator* B = NewObject<UCapTestInstigator>(GetTransientPackage());
	FCapabilityTagClaims Claims;
	const FGameplayTag Move = Tag(TEXT("CapTest.Move"));
	const FGameplayTag Dash = Tag(TEXT("CapTest.Move.Dash"));
	const FGameplayTag Fire = Tag(TEXT("CapTest.Action.Fire"));

	const uint32 Gen0 = Claims.Generation();
	Claims.AddBlock(Move, A);
	TestNotEqual(TEXT("new blocked tag bumps the generation"), Claims.Generation(), Gen0);
	TestTrue(TEXT("parent blocker blocks the child"), Claims.IsTagBlocked(Dash));
	TestTrue(TEXT("and the tag itself"), Claims.IsTagBlocked(Move));
	TestFalse(TEXT("unrelated tag"), Claims.IsTagBlocked(Fire));
	const uint32 Gen1 = Claims.Generation();
	Claims.AddBlock(Move, B);
	TestNotEqual(TEXT("a second claimant on the same tag bumps the generation (who claims is part of the verdict)"), Claims.Generation(), Gen1);
	Claims.RemoveBlock(Move, A);
	TestTrue(TEXT("still blocked by B"), Claims.IsTagBlocked(Dash));
	Claims.RemoveBlock(Move, B);
	TestFalse(TEXT("released"), Claims.IsTagBlocked(Dash));
	TestNotEqual(TEXT("released tag bumps the generation"), Claims.Generation(), Gen1);

	Claims.AddBlock(Dash, A);
	TestFalse(TEXT("a child blocker does not block the parent"), Claims.IsTagBlocked(Move));
	FGameplayTagContainer DashTags(Dash);
	TArray<FGameplayTag, TInlineAllocator<8>> Expanded;
	FCapabilityTagClaims::ExpandWithParents(DashTags, Expanded);
	TestTrue(TEXT("expanded with parents"), Expanded.Contains(Move) && Expanded.Contains(Dash) && Expanded.Contains(Tag(TEXT("CapTest"))));
	TestTrue(TEXT("expanded lookup"), Claims.IsAnyBlocked(Expanded));

	TestTrue(TEXT("first publication activates"), Claims.AddActive(Dash, A));
	TestFalse(TEXT("second claim does not"), Claims.AddActive(Dash, B));
	TestTrue(TEXT("parent query sees the published child"), Claims.HasActiveTag(Move));
	TestFalse(TEXT("unrelated query"), Claims.HasActiveTag(Fire));
	TestFalse(TEXT("one claim left"), Claims.RemoveActive(Dash, A));
	TArray<FGameplayTag> Cleared;
	B->MarkAsGarbage();
	AddExpectedMessage(TEXT("Pruned stale"), EAutomationExpectedErrorFlags::Contains, 1);
	Claims.PruneStale(TEXT("test"), [&Cleared](FGameplayTag Gone) { Cleared.Add(Gone); });
	TestEqual(TEXT("pruning the last claim clears the tag"), Cleared.Num(), 1);
	TestFalse(TEXT("parent count released"), Claims.HasActiveTag(Move));

	Claims.AddActive(Fire, A);
	AddExpectedMessage(TEXT("left residual"), EAutomationExpectedErrorFlags::Contains, 2);
	Cleared.Reset();
	Claims.RemoveAllBy(A, TEXT("test"), [&Cleared](FGameplayTag Gone) { Cleared.Add(Gone); });
	TestTrue(TEXT("RemoveAllBy clears blocks and publications"), Claims.IsEmpty() && Cleared.Num() == 1);

	// Component level: a cached CanActivate verdict follows block changes.
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* DashCap = Add<UCapProbeA>(Actor);
	DashCap->Configure(ECapabilityTickGroup::Movement, 0, {Dash});
	FTestWorld::Finish(Actor);
	Actor->Caps->BlockCapabilities(Fire, A);
	TestTrue(TEXT("unrelated block: may activate"), Actor->Caps->CanActivate(DashCap));
	Actor->Caps->BlockCapabilities(Move, A);
	TestFalse(TEXT("cache invalidated by a new blocker"), Actor->Caps->CanActivate(DashCap));
	Actor->Caps->UnblockCapabilities(Move, A);
	TestTrue(TEXT("and by its removal"), Actor->Caps->CanActivate(DashCap));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsCompositionTest, "Capabilities.Core.Composition", CapTests::Flags)
bool FCapTestsCompositionTest::RunTest(const FString&)
{
	FTestWorld W;
	auto Make = [&W](const TArray<UClass*>& CrumbClasses, const TArray<UClass*>& LocalClasses) {
		ACapTestActor* Actor = W.Begin();
		for (UClass* Class : CrumbClasses)
		{
			Cast<UCapProbe>(Actor->Caps->AddCapability(Class))->SetNetMode(ECapabilityNetMode::Crumb);
		}
		for (UClass* Class : LocalClasses)
		{
			Actor->Caps->AddCapability(Class);
		}
		FTestWorld::Finish(Actor);
		return Actor;
	};
	ACapTestActor* A = Make({UCapProbeA::StaticClass(), UCapProbeB::StaticClass()}, {UCapProbeC::StaticClass()});
	ACapTestActor* B = Make({UCapProbeB::StaticClass(), UCapProbeA::StaticClass()}, {});
	ACapTestActor* C = Make({UCapProbeA::StaticClass()}, {UCapProbeB::StaticClass()});
	TestEqual(TEXT("same crumb capabilities in any order and with other local ones: same hash"), A->Caps->GetCompositionHash(), B->Caps->GetCompositionHash());
	TestNotEqual(TEXT("a different crumb set: different hash"), A->Caps->GetCompositionHash(), C->Caps->GetCompositionHash());
	const uint16 Before = C->Caps->GetCompositionHash();
	Cast<UCapProbe>(C->Caps->AddCapability(UCapProbeD::StaticClass()))->SetNetMode(ECapabilityNetMode::Crumb);
	TestEqual(TEXT("net mode set after a runtime add is not seen until the next rebuild"), C->Caps->GetCompositionHash(), Before);
	C->Caps->RemoveCapability(C->Caps->FindCapability<UCapProbeB>());
	TestNotEqual(TEXT("composition change rebuilds the table"), C->Caps->GetCompositionHash(), Before);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsCrumbTrailTest, "Capabilities.Core.CrumbTrail", CapTests::Flags)
bool FCapTestsCrumbTrailTest::RunTest(const FString&)
{
	auto Crumb = [](uint32 Seq) {
		FCapabilityCrumb C;
		C.Seq = Seq;
		C.ControlTime = Seq * 0.01;
		return C;
	};

	// Queue: order, O(1) pops with compaction, drop-through, take-all after pops.
	FCapabilityCrumbQueue Queue;
	for (uint32 Seq = 1; Seq <= 100; ++Seq)
	{
		Queue.Push(Crumb(Seq));
	}
	bool bOrdered = true;
	for (uint32 Seq = 1; Seq <= 70; ++Seq)
	{
		bOrdered &= Queue.PopFront().Seq == Seq;
	}
	TestTrue(TEXT("pops in seq order across compactions"), bOrdered);
	TestEqual(TEXT("remaining"), Queue.Num(), 30);
	TestEqual(TEXT("front after pops"), Queue.Front().Seq, 71u);
	Queue.DropThrough(80);
	TestEqual(TEXT("drop through 80"), Queue.Front().Seq, 81u);
	const TArray<FCapabilityCrumb> Rest = Queue.TakeAll();
	TestTrue(TEXT("take-all returns the live part in order"), Rest.Num() == 20 && Rest[0].Seq == 81 && Rest.Last().Seq == 100);
	TestTrue(TEXT("empty after take-all"), Queue.IsEmpty() && Queue.LastSeq() == 0);

	// Playback: duplicates and gaps against the applied + queued position.
	FCapabilityPlayback Playback;
	Playback.Reset(4);
	FCapabilityCrumbBatch First;
	First.Epoch = 4;
	First.PrevSeq = 0;
	First.Crumbs = {Crumb(1), Crumb(2), Crumb(3)};
	int32 Seen = 0;
	FCapabilityPlayback::FEnqueueResult Result = Playback.Enqueue(TArray<FCapabilityCrumb>(First.Crumbs), First.PrevSeq, [&Seen](const FCapabilityCrumb&) { ++Seen; });
	TestTrue(TEXT("first batch queued, no gap"), Result.Queued == 3 && !Result.bGap && Seen == 3);
	Playback.LastAppliedSeq = Playback.Queue.PopFront().Seq;
	FCapabilityCrumbBatch Repeat = First;
	Result = Playback.Enqueue(TArray<FCapabilityCrumb>(Repeat.Crumbs), Repeat.PrevSeq, [](const FCapabilityCrumb&) {});
	TestTrue(TEXT("a repeated batch is all duplicates"), Result.Queued == 0 && Result.Duplicates == 3 && !Result.bGap);
	FCapabilityCrumbBatch Skipped;
	Skipped.Epoch = 4;
	Skipped.PrevSeq = 6; // 4..6 were relayed but never arrived
	Skipped.Crumbs = {Crumb(7)};
	Result = Playback.Enqueue(TArray<FCapabilityCrumb>(Skipped.Crumbs), Skipped.PrevSeq, [](const FCapabilityCrumb&) {});
	TestTrue(TEXT("gap detected, newer crumb still queued"), Result.bGap && Result.Queued == 1 && Playback.Have() == 7);

	// Clock: first sample, a faster sample wins, a slower one relaxes slowly, two epochs kept, oldest replaced.
	FCapabilityClockEstimator Clock;
	Clock.Note(1, 0.200);
	TestTrue(TEXT("first sample"), Clock.Find(1) && FMath::IsNearlyEqual(Clock.Find(1)->Offset, 0.200));
	Clock.Note(1, 0.150);
	TestTrue(TEXT("faster sample replaces"), FMath::IsNearlyEqual(Clock.Find(1)->Offset, 0.150));
	Clock.Note(1, 0.250);
	TestTrue(TEXT("slower sample relaxes"), FMath::IsNearlyEqual(Clock.Find(1)->Offset, 0.150 + 0.1 * FCapabilityClockEstimator::RelaxRate));
	Clock.Note(2, 5.0);
	TestTrue(TEXT("second epoch kept beside the first"), Clock.Find(1) && Clock.Find(2));
	Clock.Note(3, 9.0);
	TestTrue(TEXT("third epoch replaces the oldest"), !Clock.Find(1) && Clock.Find(2) && Clock.Find(3));
	Clock.Note(4, std::numeric_limits<double>::quiet_NaN());
	TestFalse(TEXT("non-finite samples ignored"), Clock.Find(4) != nullptr);
	return true;
}

// ---------------------------------------------------------------------------------------------
// Server relay, wire hygiene and trust (0.5)
// ---------------------------------------------------------------------------------------------

namespace CapTests
{
	/** Stand-in for a component, for the plain relay. */
	struct FFakeServerState : public ICapabilityServerState
	{
		TMap<uint32, FCapability> Caps;
		TSet<uint32> BlockedByServer;
		TArray<FCapabilityNetBlock> NetBlocks;
		TArray<FName> ServerKeys;
		TArray<FCapabilityNetBlock> Desired;
		int32 NumCrumb = 3;
		bool bGameValid = true;

		void AddCap(uint32 Id, bool bActive, bool bAllowInactiveEvents = false)
		{
			FCapability& Cap = Caps.Add(Id);
			Cap.bFound = true;
			Cap.bCrumb = true;
			Cap.bActive = bActive;
			Cap.bAllowsInactiveEvents = bAllowInactiveEvents;
		}
		virtual FCapability Describe(uint32 Id) const override { const FCapability* Cap = Caps.Find(Id); return Cap ? *Cap : FCapability(); }
		virtual int32 NumCrumbCapabilities() const override { return NumCrumb; }
		virtual bool IsBlockedByServer(uint32 Id) const override { return BlockedByServer.Contains(Id); }
		virtual bool HasNetBlock(const FCapabilityNetBlock& Block) const override { return NetBlocks.Contains(Block); }
		virtual int32 NumNetBlocks() const override { return NetBlocks.Num(); }
		virtual bool IsServerKey(FName Key) const override { return ServerKeys.Contains(Key); }
		virtual bool IsServerBlockDesired(const FCapabilityNetBlock& Block) const override { return Desired.Contains(Block); }
		virtual bool ValidateCrumb(const FCapabilityCrumb&) const override { return bGameValid; }
	};

	FCapabilityCrumb MakeCrumb(uint32 Seq, ECapabilityCrumbKind Kind, uint32 CapabilityId, double Time, FName Name = NAME_None, FGameplayTag CrumbTag = FGameplayTag())
	{
		FCapabilityCrumb Crumb;
		Crumb.Seq = Seq;
		Crumb.Kind = Kind;
		Crumb.CapabilityId = CapabilityId;
		Crumb.ControlTime = Time;
		Crumb.Name = Name;
		Crumb.Tag = CrumbTag;
		return Crumb;
	}

	/** A test world actor acting as a listen server for a remote player's pawn (no net driver; RPCs run locally). */
	struct FServerActor
	{
		ACapTestActor* Actor = nullptr;
		APlayerState* Player = nullptr;

		UCapabilityComponent* Caps() const { return Actor->Caps; }
		uint16 Epoch() const { return Actor->Caps->GetControlEpoch(); }
		void Receive(TArray<FCapabilityCrumb> Crumbs) const
		{
			FCapabilityCrumbBatch Batch;
			Batch.Epoch = Epoch();
			Batch.Crumbs = MoveTemp(Crumbs);
			Actor->Caps->TestReceiveFromControlClient(Batch);
		}
		int32 RelayedCrumbs() const
		{
			int32 Count = 0;
			for (const FCapabilityCrumbBatch& Batch : Actor->Caps->TestTakeRelays())
			{
				Count += Batch.Crumbs.Num();
			}
			return Count;
		}
	};

	/** Actor with the given capabilities (configured by Setup before BeginPlay), then server for a remote player. */
	FServerActor MakeServerActor(FTestWorld& W, TFunctionRef<void(ACapTestActor*)> Setup, bool bRemotePlayer = true)
	{
		FServerActor Out;
		Out.Actor = W.Begin();
		Setup(Out.Actor);
		FTestWorld::Finish(Out.Actor);
		if (bRemotePlayer)
		{
			Out.Player = W.World->SpawnActor<APlayerState>();
		}
		Out.Actor->Caps->TestActAsServerFor(Out.Player);
		W.Tick();
		Out.Actor->Caps->TestTakeRelays();
		Out.Actor->Caps->TestTakeUndoNotices();
		return Out;
	}

	int32 CountNetInstigatorObjects()
	{
		int32 Count = 0;
		for (TObjectIterator<UCapabilityNetInstigator> It; It; ++It)
		{
			Count += IsValid(*It) ? 1 : 0;
		}
		return Count;
	}

	struct FScopedCVar
	{
		IConsoleVariable* Var = nullptr;
		FString Old;
		FScopedCVar(const TCHAR* Name, const FString& Value)
		{
			Var = IConsoleManager::Get().FindConsoleVariable(Name);
			check(Var);
			Old = Var->GetString();
			Var->Set(*Value, ECVF_SetByCode);
		}
		~FScopedCVar() { Var->Set(*Old, ECVF_SetByCode); }
	};

	/** Writes a batch header the way CapabilityWire does (for hand-made, hostile batches). */
	void WriteHeader(FBitWriter& Writer, uint16 Epoch, uint8 Version, uint32 Count, bool bIndexed = false)
	{
		Writer << Epoch;
		Writer.SerializeBits(&Version, CapabilityWire::VersionBits);
		uint16 Hash = 0;
		Writer << Hash;
		uint8 Indexed = bIndexed ? 1 : 0;
		Writer.SerializeBits(&Indexed, 1);
		uint32 PrevSeq = 0;
		Writer.SerializeIntPacked(PrevSeq);
		Writer.SerializeIntPacked(Count);
	}

	/** One Unblock crumb with a name written as a raw string (never turned into an FName on this side). */
	void WriteRawNameUnblock(FBitWriter& Writer, const FString& Plain)
	{
		uint8 Next = 1;
		Writer.SerializeBits(&Next, 1);
		uint8 Kind = static_cast<uint8>(ECapabilityCrumbKind::Unblock);
		Writer.SerializeBits(&Kind, 3);
		uint8 CrumbFlags = 1; // name only
		Writer.SerializeBits(&CrumbFlags, 3);
		uint32 TimeOffset = 0;
		Writer.SerializeIntPacked(TimeOffset);
		uint8 Known = 0;
		Writer.SerializeBits(&Known, 1);
		uint8 Hardcoded = 0;
		Writer.SerializeBits(&Hardcoded, 1);
		uint8 Ansi = 1;
		Writer.SerializeBits(&Ansi, 1);
		uint32 Length = Plain.Len();
		Writer.SerializeIntPacked(Length);
		for (const TCHAR Char : Plain)
		{
			uint8 Byte = static_cast<uint8>(Char);
			Writer << Byte;
		}
		uint32 Number = 0;
		Writer.SerializeIntPacked(Number);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsServerRelayTest, "Capabilities.Core.ServerRelay", CapTests::Flags)
bool FCapTestsServerRelayTest::RunTest(const FString&)
{
	FCapabilityServerLimits Limits;
	Limits.MaxCrumbsPerSecond = 3;
	Limits.MaxIdleDeactivatesPerSecond = 2;
	const double Now = 1000.0;

	// Seqs strictly grow within the epoch, by at most MaxSeqJump.
	{
		FCapabilityServerRelay Relay;
		FCapabilityCrumb C = MakeCrumb(1, ECapabilityCrumbKind::Event, 7, Now);
		TestTrue(TEXT("seq 1 admitted"), Relay.Admit(C, Now, Limits));
		C.Seq = 1;
		TestFalse(TEXT("repeat refused"), Relay.Admit(C, Now, Limits));
		C.Seq = 10;
		TestTrue(TEXT("forward step admitted"), Relay.Admit(C, Now, Limits));
		C.Seq = 5;
		TestFalse(TEXT("seq going back refused"), Relay.Admit(C, Now, Limits));
		C.Seq = 10 + Limits.MaxSeqJump + 1;
		TestFalse(TEXT("jump beyond MaxSeqJump refused"), Relay.Admit(C, Now, Limits));
		C.Seq = 0xFFFFFFFFu;
		TestFalse(TEXT("seq at the top of the range refused"), Relay.Admit(C, Now, Limits));
		TestEqual(TEXT("position unchanged by refusals"), Relay.LastAdmittedSeq, 10u);
		Relay.ResetEpoch();
		C.Seq = 1;
		TestTrue(TEXT("a new epoch starts over"), Relay.Admit(C, Now, Limits));
	}

	// Control times may not run ahead of the epoch's anchor by more than the tolerance, and never go back.
	{
		FCapabilityServerRelay Relay;
		FCapabilityCrumb First = MakeCrumb(1, ECapabilityCrumbKind::Event, 7, Now - 0.050);
		Relay.Admit(First, Now, Limits);
		TestEqual(TEXT("honest time untouched"), First.ControlTime, Now - 0.050);
		FCapabilityCrumb Future = MakeCrumb(2, ECapabilityCrumbKind::Event, 7, Now + 59.0 * 3600.0);
		Relay.Admit(Future, Now + 0.010, Limits);
		// The anchor may follow a faster sample in the first seconds, but by AnchorSlack at most.
		TestTrue(TEXT("+59 h clamped to the anchor plus tolerance"), Future.ControlTime <= Now + 0.010 - 0.050 + Limits.AnchorSlack + Limits.TimeTolerance + 1e-9);
		FCapabilityCrumb Back = MakeCrumb(3, ECapabilityCrumbKind::Event, 7, Now - 3600.0);
		Relay.Admit(Back, Now + 0.020, Limits);
		TestEqual(TEXT("time going back clamped to the last one"), Back.ControlTime, Future.ControlTime);
		// Stepping ahead batch by batch cannot move the anchor once the window is over.
		double Server = Now + Limits.AnchorWindow + 1.0;
		double Time = 0.0;
		for (uint32 Seq = 4; Seq < 200; ++Seq)
		{
			FCapabilityCrumb Step = MakeCrumb(Seq, ECapabilityCrumbKind::Event, 7, Server + 10.0);
			Relay.Admit(Step, Server, Limits);
			Time = Step.ControlTime;
			Server += 0.016;
		}
		TestTrue(TEXT("creeping ahead stays within the tolerance"), Time <= Server - 0.016 - 0.050 + Limits.AnchorSlack + Limits.TimeTolerance + 1e-9);
	}

	FFakeServerState State;
	State.AddCap(1, true);
	State.AddCap(2, false);
	State.AddCap(3, false, true);
	const FGameplayTag Move = Tag(TEXT("CapTest.Move"));
	const FCapabilityNetBlock Stun{Move, TEXT("Stun")};
	State.NetBlocks.Add(Stun);

	// An Unblock of a key that has no block is refused without side effects or an undo notice.
	{
		FCapabilityServerRelay Relay;
		const FCapabilityCrumbDecision Unknown = Relay.Validate(MakeCrumb(10, ECapabilityCrumbKind::Unblock, 0, Now, TEXT("Evil_1"), Move), State, Now, Limits);
		TestTrue(TEXT("unknown unblock refused"), Unknown.Verdict == ECapabilityCrumbVerdict::Reject && !Unknown.bUndo);
		const FCapabilityCrumbDecision Known = Relay.Validate(MakeCrumb(11, ECapabilityCrumbKind::Unblock, 0, Now, TEXT("Stun"), Move), State, Now, Limits);
		TestTrue(TEXT("unblock of an existing block accepted"), Known.Verdict == ECapabilityCrumbVerdict::Accept);
		// Unblocks count in the rate window (3 per second here): two events fill it, the next unblock is refused.
		Relay.Validate(MakeCrumb(12, ECapabilityCrumbKind::Event, 1, Now), State, Now, Limits);
		Relay.Validate(MakeCrumb(13, ECapabilityCrumbKind::Event, 1, Now), State, Now, Limits);
		const FCapabilityCrumbDecision Limited = Relay.Validate(MakeCrumb(14, ECapabilityCrumbKind::Unblock, 0, Now, TEXT("Stun"), Move), State, Now, Limits);
		TestTrue(TEXT("unblock rate limited, control side told to restore"), Limited.Verdict == ECapabilityCrumbVerdict::Reject && Limited.bUndo);
	}

	// Deactivations of inactive capabilities are neither applied nor relayed (except the epoch's publication).
	{
		FCapabilityServerRelay Relay;
		TestTrue(TEXT("publication deactivation relayed"),
			Relay.Validate(MakeCrumb(2, ECapabilityCrumbKind::Deactivate, 2, Now), State, Now, Limits).Verdict == ECapabilityCrumbVerdict::Accept);
		TestTrue(TEXT("idle deactivation ignored"),
			Relay.Validate(MakeCrumb(20, ECapabilityCrumbKind::Deactivate, 2, Now), State, Now, Limits).Verdict == ECapabilityCrumbVerdict::Ignore);
		Relay.Validate(MakeCrumb(21, ECapabilityCrumbKind::Deactivate, 2, Now), State, Now, Limits);
		const FCapabilityCrumbDecision Flood = Relay.Validate(MakeCrumb(22, ECapabilityCrumbKind::Deactivate, 2, Now), State, Now, Limits);
		TestTrue(TEXT("idle deactivations over budget rejected without an undo"), Flood.Verdict == ECapabilityCrumbVerdict::Reject && !Flood.bUndo);
		for (int32 I = 0; I < 10; ++I)
		{
			TestTrue(TEXT("stopping an active capability always passes"),
				Relay.Validate(MakeCrumb(30 + I, ECapabilityCrumbKind::Deactivate, 1, Now), State, Now, Limits).Verdict == ECapabilityCrumbVerdict::Accept);
		}
		TestFalse(TEXT("batches above MaxBatchCrumbs are dropped"), FCapabilityServerRelay::AdmitBatchSize(Limits.MaxBatchCrumbs + 1, Limits));
		TestTrue(TEXT("batches up to MaxBatchCrumbs pass"), FCapabilityServerRelay::AdmitBatchSize(Limits.MaxBatchCrumbs, Limits));
	}

	// Validated refuses what server blocks forbid and events of inactive capabilities; Trusted takes them.
	State.BlockedByServer.Add(2);
	for (const ECapabilityNetTrust Trust : {ECapabilityNetTrust::Validated, ECapabilityNetTrust::Trusted})
	{
		FCapabilityServerLimits ModeLimits = Limits;
		ModeLimits.Trust = Trust;
		const bool bValidated = Trust == ECapabilityNetTrust::Validated;
		FCapabilityServerRelay Relay;
		const FCapabilityCrumbDecision Activate = Relay.Validate(MakeCrumb(40, ECapabilityCrumbKind::Activate, 2, Now), State, Now, ModeLimits);
		TestEqual(bValidated ? TEXT("validated: blocked activation refused") : TEXT("trusted: blocked activation taken"),
			Activate.Verdict == ECapabilityCrumbVerdict::Reject, bValidated);
		TestEqual(TEXT("a refused activation is undone on the control side"), Activate.bUndo, bValidated);
		Relay.NoteDecision(MakeCrumb(40, ECapabilityCrumbKind::Activate, 2, Now), Activate);
		FCapabilityServerRelay Fresh;
		const FCapabilityCrumbDecision Event = Fresh.Validate(MakeCrumb(41, ECapabilityCrumbKind::Event, 2, Now), State, Now, ModeLimits);
		TestEqual(bValidated ? TEXT("validated: event of an inactive capability refused") : TEXT("trusted: event of an inactive capability taken"),
			Event.Verdict == ECapabilityCrumbVerdict::Reject, bValidated);
		TestTrue(TEXT("bAllowEventsWhileInactive opts out"),
			Fresh.Validate(MakeCrumb(42, ECapabilityCrumbKind::Event, 3, Now), State, Now, ModeLimits).Verdict == ECapabilityCrumbVerdict::Accept);
	}

	// Sizes, names and ids.
	{
		FCapabilityServerRelay Relay;
		const FName LongKey(*FString::ChrN(Limits.MaxKeyLength + 1, TEXT('k')));
		TestTrue(TEXT("block key longer than MaxKeyLength refused"),
			Relay.Validate(MakeCrumb(50, ECapabilityCrumbKind::Block, 0, Now, LongKey, Move), State, Now, Limits).Verdict == ECapabilityCrumbVerdict::Reject);
		FCapabilityCrumb Refused = MakeCrumb(51, ECapabilityCrumbKind::Block, 0, Now, NAME_None, Move);
		Refused.bWireNameRefused = true;
		TestTrue(TEXT("a name the wire refused to create is refused"), Relay.Validate(Refused, State, Now, Limits).Verdict == ECapabilityCrumbVerdict::Reject);
		const FCapabilityCrumbDecision Forged = Relay.Validate(MakeCrumb(52, ECapabilityCrumbKind::Activate, 999, Now), State, Now, Limits);
		TestTrue(TEXT("unknown capability id refused and undone"), Forged.Verdict == ECapabilityCrumbVerdict::Reject && Forged.bUndo);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsPlaybackResyncTest, "Capabilities.Core.PlaybackResync", CapTests::Flags)
bool FCapTestsPlaybackResyncTest::RunTest(const FString&)
{
	// Gap recovery state (moved out of the component): a gap waits for a snapshot that covers it, a stall is reported
	// once, and a new epoch drops a gap of the old one.
	FCapabilityPlayback Playback;
	Playback.Reset(5);
	Playback.NoteGap(5, 12, 100.0);
	Playback.NoteGap(5, 9, 100.5);
	TestTrue(TEXT("gap noted up to the highest seq"), Playback.Resync.bNeeded && Playback.Resync.Seq == 12 && Playback.Resync.Since == 100.0);
	TestFalse(TEXT("an older snapshot does not cover it"), Playback.SnapshotCoversResync(5, 11));
	TestTrue(TEXT("a snapshot at the seq does"), Playback.SnapshotCoversResync(5, 12));
	TestTrue(TEXT("so does one of a newer epoch"), Playback.SnapshotCoversResync(6, 0));
	TestFalse(TEXT("no stall before 2 s"), Playback.TakeResyncStall(101.9));
	TestTrue(TEXT("stall after 2 s"), Playback.TakeResyncStall(102.1));
	TestFalse(TEXT("reported once"), Playback.TakeResyncStall(110.0));
	Playback.Reset(5);
	TestTrue(TEXT("same epoch keeps the gap"), Playback.Resync.bNeeded);
	Playback.Reset(6);
	TestFalse(TEXT("another epoch drops it"), Playback.Resync.bNeeded);

	// Admission over a batch (moved out of ReceiveOnServer): refused crumbs are reported and removed, order kept.
	FCapabilityServerRelay Relay;
	FCapabilityServerLimits Limits;
	TArray<FCapabilityCrumb> Crumbs;
	for (const uint32 Seq : {1u, 2u, 2u, 1u, 5u, 4u, 6u})
	{
		Crumbs.Add(MakeCrumb(Seq, ECapabilityCrumbKind::Event, 7, 10.0));
	}
	TArray<uint32> Refused;
	const int32 Admitted = Relay.AdmitBatch(Crumbs, 10.0, Limits, [&Refused](const FCapabilityCrumb& Crumb, bool bAdmitted) {
		if (!bAdmitted)
		{
			Refused.Add(Crumb.Seq);
		}
	});
	TestEqual(TEXT("admitted count"), Admitted, 4);
	TestTrue(TEXT("admitted in order"), Crumbs.Num() == 4 && Crumbs[0].Seq == 1 && Crumbs[1].Seq == 2 && Crumbs[2].Seq == 5 && Crumbs[3].Seq == 6);
	TestTrue(TEXT("refused reported"), Refused == TArray<uint32>({2u, 1u, 4u}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsWireHostileTest, "Capabilities.Core.WireHostile", CapTests::Flags)
bool FCapTestsWireHostileTest::RunTest(const FString&)
{
	// A valid batch to mangle.
	FCapabilityCrumbBatch Valid;
	Valid.Epoch = 4;
	for (uint32 Seq = 1; Seq <= 6; ++Seq)
	{
		Valid.Crumbs.Add(MakeCrumb(Seq, ECapabilityCrumbKind::Event, 0x1234, 50.0 + Seq * 0.01, TEXT("Wave")));
	}
	FBitWriter Writer(0, true);
	bool bOk = false;
	Valid.NetSerialize(Writer, nullptr, bOk);
	TestTrue(TEXT("valid batch written"), bOk);
	// Reading past the end is the point here: no ensure, one error line per overflow.
	FScopedCVar NoEnsure(TEXT("net.BitReader.EnsureOnOverflow"), TEXT("0"));
	AddExpectedMessage(TEXT("SetOverflowed"), EAutomationExpectedErrorFlags::Contains, 0);

	auto Read = [](const uint8* Data, int64 Bits, FCapabilityCrumbBatch& Out) {
		FBitReader Reader(const_cast<uint8*>(Data), Bits);
		bool bReadOk = false;
		Out.NetSerialize(Reader, nullptr, bReadOk);
		return bReadOk && !Reader.IsError();
	};
	FCapabilityCrumbBatch Out;
	TestTrue(TEXT("valid batch reads"), Read(Writer.GetData(), Writer.GetNumBits(), Out) && Out.Crumbs.Num() == 6);

	// Truncated at every length: never a crash, never success.
	int32 TruncatedOk = 0;
	for (int64 Bits = 0; Bits < Writer.GetNumBits(); Bits += 3)
	{
		TruncatedOk += Read(Writer.GetData(), Bits, Out) ? 1 : 0;
	}
	TestEqual(TEXT("every truncation fails to read"), TruncatedOk, 0);

	// Another format version is refused.
	TArray<uint8> Bytes(Writer.GetData(), static_cast<int32>(Writer.GetNumBytes()));
	Bytes[2] |= 0x07; // the 3 version bits follow the 16-bit epoch
	AddExpectedMessage(TEXT("wire version"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("other wire version refused"), Read(Bytes.GetData(), Writer.GetNumBits(), Out));

	// More crumbs than any reader accepts.
	{
		FBitWriter Big(0, true);
		WriteHeader(Big, 1, CapabilityWire::Version, 4097);
		TestFalse(TEXT("4097 crumbs refused"), Read(Big.GetData(), Big.GetNumBits(), Out));
	}
	// A name back reference to a name the batch never carried.
	{
		FBitWriter Bad(0, true);
		WriteHeader(Bad, 1, CapabilityWire::Version, 1);
		uint64 Base = 0;
		Bad.SerializeIntPacked64(Base);
		uint8 Next = 1;
		Bad.SerializeBits(&Next, 1);
		uint8 Kind = static_cast<uint8>(ECapabilityCrumbKind::Event);
		Bad.SerializeBits(&Kind, 3);
		uint8 CrumbFlags = 1;
		Bad.SerializeBits(&CrumbFlags, 3);
		uint32 Id = 77;
		Bad << Id;
		uint32 Offset = 0;
		Bad.SerializeIntPacked(Offset);
		uint8 Known = 1;
		Bad.SerializeBits(&Known, 1);
		uint32 Index = 5;
		Bad.SerializeIntPacked(Index);
		TestFalse(TEXT("dangling name reference refused"), Read(Bad.GetData(), Bad.GetNumBits(), Out));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsWireNamesTest, "Capabilities.Core.WireNames", CapTests::Flags)
bool FCapTestsWireNamesTest::RunTest(const FString&)
{
	// Names from the wire are created only within a budget. With the budget used up, a hostile batch of unique
	// keys creates no name at all: the crumbs come out marked refused (and the server refuses them).
	const FString Prefix = FString::Printf(TEXT("CapTestEvil%08x_"), FMath::Rand());
	FScopedCVar Budget(TEXT("capabilities.Net.MaxWireNames"), FString::FromInt(CapabilityWire::GetCreatedNames()));
	AddInfo(FString::Printf(TEXT("wire names created %d, budget %d"), CapabilityWire::GetCreatedNames(), Budget.Var->GetInt()));
	// The refusal warning repeats at most every 10 s: expected once for the whole spec.
	AddExpectedMessage(TEXT("name budget"), EAutomationExpectedErrorFlags::Contains, 0);
	bool bDirectRefused = false;
	TestTrue(TEXT("a new name over budget resolves to none"), CapabilityWire::ResolveName(*(Prefix + TEXT("Direct")), 0, bDirectRefused).IsNone() && bDirectRefused);
	TestTrue(TEXT("a numbered new name too"), CapabilityWire::ResolveName(*(Prefix + TEXT("7")), 0, bDirectRefused).IsNone() && bDirectRefused);
	constexpr int32 Keys = 64;
	FBitWriter Writer(0, true);
	WriteHeader(Writer, 1, CapabilityWire::Version, Keys);
	uint64 Base = 0;
	Writer.SerializeIntPacked64(Base);
	for (int32 I = 0; I < Keys; ++I)
	{
		WriteRawNameUnblock(Writer, Prefix + FString::FromInt(I));
	}
	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FCapabilityCrumbBatch In;
	bool bOk = false;
	In.NetSerialize(Reader, nullptr, bOk);
	TestTrue(TEXT("hostile batch still parses"), bOk && In.Crumbs.Num() == Keys);
	int32 Refused = 0;
	for (const FCapabilityCrumb& Crumb : In.Crumbs)
	{
		Refused += (Crumb.bWireNameRefused && Crumb.Name.IsNone()) ? 1 : 0;
	}
	TestEqual(TEXT("every unknown name refused"), Refused, Keys);
	int32 Created = 0;
	for (int32 I = 0; I < Keys; ++I)
	{
		// The string entry, not IsNone(): a lookup of "X_5" for an unknown "X" is None with number 6, which is not IsNone().
		Created += FName(*(Prefix + FString::FromInt(I)), FNAME_Find).GetComparisonIndex().IsNone() ? 0 : 1;
	}
	TestEqual(TEXT("no name was created"), Created, 0);

	// Names the process already has always resolve, budget or not.
	bool bRefused = true;
	TestEqual(TEXT("existing name resolves"), CapabilityWire::ResolveName(TEXT("Wave"), 0, bRefused), FName(TEXT("Wave")));
	TestFalse(TEXT("and is not refused"), bRefused);
	TestEqual(TEXT("numbered existing name resolves"), CapabilityWire::ResolveName(TEXT("Wave"), 3, bRefused), FName(TEXT("Wave"), 3));
	{
		FScopedCVar More(TEXT("capabilities.Net.MaxWireNames"), FString::FromInt(CapabilityWire::GetCreatedNames() + 1));
		const FString Fresh = Prefix + TEXT("Fresh");
		TestEqual(TEXT("within the budget a new name is created"), CapabilityWire::ResolveName(*Fresh, 0, bRefused), FName(*Fresh));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsMaliciousClientTest, "Capabilities.Net.MaliciousClient", CapTests::Flags)
bool FCapTestsMaliciousClientTest::RunTest(const FString&)
{
	FTestWorld W;
	UCapProbeCrumbA* Sprint = nullptr;
	UCapProbeCrumbB* Emote = nullptr;
	FServerActor Server = MakeServerActor(W, [&](ACapTestActor* Actor) {
		Sprint = Add<UCapProbeCrumbA>(Actor);
		Emote = Add<UCapProbeCrumbB>(Actor);
		Sprint->Configure(ECapabilityTickGroup::Movement, 0, {Tag(TEXT("CapTest.Move.Dash"))});
	});
	TestTrue(TEXT("acts as a server for a remote control side"), Server.Caps()->IsNetworked() && !Server.Caps()->HasControl() && Server.Epoch() > 0);
	const FGameplayTag Move = Tag(TEXT("CapTest.Move"));
	double Time = FPlatformTime::Seconds();
	uint32 Seq = 0;

	// 4096 unique Unblocks (64 batches of 64) create no instigator object and relay nothing.
	const int32 ObjectsBefore = CountNetInstigatorObjects();
	for (int32 B = 0; B < 64; ++B)
	{
		TArray<FCapabilityCrumb> Crumbs;
		for (int32 I = 0; I < 64; ++I)
		{
			Crumbs.Add(MakeCrumb(++Seq, ECapabilityCrumbKind::Unblock, 0, Time, FName(*FString::Printf(TEXT("CapTestKey_%d"), B * 64 + I)), Move));
		}
		Server.Receive(MoveTemp(Crumbs));
	}
	TestEqual(TEXT("no instigator objects created"), CountNetInstigatorObjects(), ObjectsBefore);
	TestEqual(TEXT("component holds no instigators"), Server.Caps()->TestNumNetInstigators(), 0);
	TestEqual(TEXT("nothing relayed"), Server.RelayedCrumbs(), 0);
	TestEqual(TEXT("no undo notices sent back"), Server.Caps()->TestTakeUndoNotices().Num(), 0);

	// An oversized batch is dropped whole.
	{
		TArray<FCapabilityCrumb> Crumbs;
		for (int32 I = 0; I < 65; ++I)
		{
			Crumbs.Add(MakeCrumb(++Seq, ECapabilityCrumbKind::Activate, Emote->GetNetId(), Time));
		}
		AddExpectedMessage(TEXT("client batch of 65 crumbs dropped"), EAutomationExpectedErrorFlags::Contains, 1);
		Server.Receive(MoveTemp(Crumbs));
		TestFalse(TEXT("nothing of an oversized batch applied"), Emote->IsActive());
		TestEqual(TEXT("nor relayed"), Server.RelayedCrumbs(), 0);
	}
	// A Deactivate flood of an inactive capability is never relayed.
	for (int32 B = 0; B < 16; ++B)
	{
		TArray<FCapabilityCrumb> Crumbs;
		for (int32 I = 0; I < 64; ++I)
		{
			Crumbs.Add(MakeCrumb(++Seq, ECapabilityCrumbKind::Deactivate, Emote->GetNetId(), Time));
		}
		Server.Receive(MoveTemp(Crumbs));
	}
	TestEqual(TEXT("idle deactivations relayed to nobody"), Server.RelayedCrumbs(), 0);
	TestTrue(TEXT("and counted as ignored"), Server.Caps()->GetNetStats().Ignored > 0);

	// Activate seq N, then a Deactivate with a lower seq: refused, so the server agrees with every observer.
	const uint32 ActivateSeq = ++Seq;
	Server.Receive({MakeCrumb(ActivateSeq, ECapabilityCrumbKind::Activate, Sprint->GetNetId(), Time)});
	TestTrue(TEXT("activation applied"), Sprint->IsActive());
	Server.Receive({MakeCrumb(ActivateSeq - 5, ECapabilityCrumbKind::Deactivate, Sprint->GetNetId(), Time)});
	TestTrue(TEXT("a deactivation with an older seq is refused"), Sprint->IsActive());
	TArray<FCapabilityCrumbBatch> Relays = Server.Caps()->TestTakeRelays();
	TestTrue(TEXT("only the activation was relayed"), Relays.Num() == 1 && Relays[0].Crumbs.Num() == 1 && Relays[0].Crumbs[0].Seq == ActivateSeq);
	Server.Receive({MakeCrumb(0xFFFFFFFFu, ECapabilityCrumbKind::Event, Sprint->GetNetId(), Time)});
	TestEqual(TEXT("seq jump to the top refused"), Server.RelayedCrumbs(), 0);

	// An event stamped 59 h ahead is relayed with a time near the server's clock.
	Server.Receive({MakeCrumb(++Seq, ECapabilityCrumbKind::Event, Sprint->GetNetId(), Time + 59.0 * 3600.0)});
	Relays = Server.Caps()->TestTakeRelays();
	if (TestEqual(TEXT("future event relayed"), Relays.Num(), 1))
	{
		TestTrue(TEXT("its time clamped near now"), Relays[0].Crumbs[0].ControlTime < FPlatformTime::Seconds() + 1.5);
	}

	// Keys that come and go leave no instigators behind.
	for (int32 I = 0; I < 50; ++I)
	{
		const FName Key(*FString::Printf(TEXT("CapTestRoot_%d"), I));
		Server.Receive({MakeCrumb(++Seq, ECapabilityCrumbKind::Block, 0, Time, Key, Move), MakeCrumb(++Seq, ECapabilityCrumbKind::Unblock, 0, Time, Key, Move)});
	}
	TestEqual(TEXT("instigators released with their last block"), Server.Caps()->TestNumNetInstigators(), 0);
	TestEqual(TEXT("blocks relayed (state changes)"), Server.RelayedCrumbs(), 100);
	TestFalse(TEXT("no block left"), Server.Caps()->IsBlocked(Move));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsStunVsSprintTest, "Capabilities.Net.StunVsSprint", CapTests::Flags)
bool FCapTestsStunVsSprintTest::RunTest(const FString&)
{
	// The server stuns (blocks Move) while a client controls the pawn; the client's sprint activation, sent before
	// it learned about the stun, arrives afterwards.
	for (const ECapabilityNetTrust Trust : {ECapabilityNetTrust::Validated, ECapabilityNetTrust::Trusted})
	{
		const bool bValidated = Trust == ECapabilityNetTrust::Validated;
		FTestWorld W;
		UCapProbeCrumbA* Sprint = nullptr;
		UCapProbeCrumbB* Wave = nullptr;
		FServerActor Server = MakeServerActor(W, [&](ACapTestActor* Actor) {
			Actor->Caps->NetTrust = Trust;
			Sprint = Add<UCapProbeCrumbA>(Actor);
			Sprint->Configure(ECapabilityTickGroup::Movement, 0, {Tag(TEXT("CapTest.Move.Dash"))});
			Wave = Add<UCapProbeCrumbB>(Actor);
		});
		Server.Caps()->NetBlockCapabilities(Tag(TEXT("CapTest.Move")), TEXT("Stun"));
		const double Time = FPlatformTime::Seconds();
		Server.Receive({MakeCrumb(1, ECapabilityCrumbKind::Activate, Sprint->GetNetId(), Time)});
		TestEqual(bValidated ? TEXT("validated: sprint does not slip through the stun") : TEXT("trusted: the client's word is taken"),
			Sprint->IsActive(), !bValidated);
		TestEqual(TEXT("relayed only when taken"), Server.RelayedCrumbs(), bValidated ? 0 : 1);
		TestEqual(TEXT("the client is told to undo it (validated)"), Server.Caps()->TestTakeUndoNotices().Num(), bValidated ? 1 : 0);
		// An event of the (on the server) inactive emote capability.
		Server.Receive({MakeCrumb(2, ECapabilityCrumbKind::Event, Wave->GetNetId(), Time)});
		TestEqual(bValidated ? TEXT("validated: event of an inactive capability refused") : TEXT("trusted: event taken"), Wave->EventsReceived, bValidated ? 0 : 1);
		Server.Caps()->NetUnblockCapabilities(Tag(TEXT("CapTest.Move")), TEXT("Stun"));
		Server.Receive({MakeCrumb(3, ECapabilityCrumbKind::Activate, Sprint->GetNetId(), Time)});
		TestTrue(TEXT("after the stun the sprint is accepted"), Sprint->IsActive());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRuntimeGrantTest, "Capabilities.Net.RuntimeGrant", CapTests::Flags)
bool FCapTestsRuntimeGrantTest::RunTest(const FString&)
{
	// The server grants a crumb capability at runtime; until the client adds it too, the client's compact ids
	// still name the previous composition. The server decodes them with the previous table instead of dropping them.
	FTestWorld W;
	UCapProbeCrumbA* A = nullptr;
	UCapProbeCrumbB* B = nullptr;
	FServerActor Server = MakeServerActor(W, [&](ACapTestActor* Actor) {
		A = Add<UCapProbeCrumbA>(Actor);
		B = Add<UCapProbeCrumbB>(Actor);
	});
	const uint16 OldHash = Server.Caps()->GetCompositionHash();
	// The client's table: crumb capabilities sorted by id; its wire index is the position + 1.
	TArray<uint32> OldIds = {A->GetNetId(), B->GetNetId()};
	OldIds.Sort();
	auto Indexed = [&](uint32 Seq, ECapabilityCrumbKind Kind, uint32 Id) {
		FCapabilityCrumb Crumb = MakeCrumb(Seq, Kind, 0, FPlatformTime::Seconds());
		Crumb.WireIndex = static_cast<uint16>(OldIds.IndexOfByKey(Id) + 1);
		return Crumb;
	};
	auto ReceiveIndexed = [&](TArray<FCapabilityCrumb> Crumbs) {
		FCapabilityCrumbBatch Batch;
		Batch.Epoch = Server.Epoch();
		Batch.bIndexed = true;
		Batch.CompositionHash = OldHash;
		Batch.Crumbs = MoveTemp(Crumbs);
		Server.Caps()->TestReceiveFromControlClient(Batch);
	};
	TestFalse(TEXT("composition settled"), Server.Caps()->SendsFullCapabilityIds());
	Server.Caps()->AddCapability(UCapProbeCrumbC::StaticClass());
	TestNotEqual(TEXT("granting changes the composition"), Server.Caps()->GetCompositionHash(), OldHash);
	TestTrue(TEXT("the server sends full ids for a while"), Server.Caps()->SendsFullCapabilityIds());
	ReceiveIndexed({Indexed(1, ECapabilityCrumbKind::Activate, B->GetNetId())});
	TestTrue(TEXT("activation by an old-table index is understood"), B->IsActive());
	TestEqual(TEXT("and relayed"), Server.RelayedCrumbs(), 1);
	TestEqual(TEXT("no mismatch"), Server.Caps()->GetNetStats().CompositionMismatches, 0u);

	// A composition that is neither the current nor the previous one does not decode: dropped, and the control side is
	// told (it then sends full ids and publishes its state again).
	{
		AddExpectedMessage(TEXT("different capability composition"), EAutomationExpectedErrorFlags::Contains, 1);
		FCapabilityCrumbBatch Batch;
		Batch.Epoch = Server.Epoch();
		Batch.bIndexed = true;
		Batch.CompositionHash = static_cast<uint16>(OldHash ^ 0x5A5A);
		Batch.Crumbs.Add(Indexed(2, ECapabilityCrumbKind::Deactivate, B->GetNetId()));
		Server.Caps()->TestReceiveFromControlClient(Batch);
		TestEqual(TEXT("an undecodable batch is counted"), Server.Caps()->GetNetStats().CompositionMismatches, 1u);
		TestTrue(TEXT("and not applied"), B->IsActive());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsServerChunksTest, "Capabilities.Net.ServerChunks", CapTests::Flags)
bool FCapTestsServerChunksTest::RunTest(const FString&)
{
	// The server's own crumbs (server control) leave in batches no reader refuses, chained by PrevSeq.
	FTestWorld W;
	UCapProbeCrumbA* A = nullptr;
	FServerActor Server = MakeServerActor(W, [&](ACapTestActor* Actor) { A = Add<UCapProbeCrumbA>(Actor); }, false);
	TestTrue(TEXT("the server controls"), Server.Caps()->IsNetworked() && Server.Caps()->HasControl());
	FScopedCVar Chunk(TEXT("capabilities.Net.RelayBatchCrumbs"), TEXT("8"));
	for (int32 I = 0; I < 20; ++I)
	{
		A->FireEvent(I);
	}
	Server.Caps()->FlushCrumbsNow();
	const TArray<FCapabilityCrumbBatch> Relays = Server.Caps()->TestTakeRelays();
	TestEqual(TEXT("20 crumbs in 3 batches"), Relays.Num(), 3);
	bool bChained = Relays.Num() == 3;
	for (int32 I = 1; I < Relays.Num(); ++I)
	{
		bChained &= Relays[I].PrevSeq == Relays[I - 1].Crumbs.Last().Seq && Relays[I].Crumbs.Num() <= 8;
	}
	TestTrue(TEXT("each within the limit, PrevSeq chained"), bChained);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsKeepAwakeTest, "Capabilities.Net.KeepAwake", CapTests::Flags)
bool FCapTestsKeepAwakeTest::RunTest(const FString&)
{
	// While a client decides, the server keeps the actor awake even when game code makes it dormant later.
	FTestWorld W;
	FServerActor Server = MakeServerActor(W, [&](ACapTestActor* Actor) { Add<UCapProbeCrumbA>(Actor); });
	Server.Actor->SetNetDormancy(DORM_DormantAll);
	W.Tick();
	TestEqual(TEXT("dormancy set by game code is lifted"), static_cast<int32>(Server.Actor->NetDormancy), static_cast<int32>(DORM_Awake));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsCompositionOnceTest, "Capabilities.Core.CompositionAtBeginPlay", CapTests::Flags)
bool FCapTestsCompositionOnceTest::RunTest(const FString&)
{
	// Default capabilities created in BeginPlay are the initial composition, not a change: compact ids at once.
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	Actor->Caps->DefaultCapabilities.Add(UCapProbeCrumbA::StaticClass());
	Actor->Caps->DefaultCapabilities.Add(UCapProbeCrumbB::StaticClass());
	Actor->Caps->DefaultCapabilities.Add(UCapProbeCrumbC::StaticClass());
	FTestWorld::Finish(Actor);
	TestEqual(TEXT("three default crumb capabilities"), Actor->Caps->GetCapabilities().Num(), 3);
	TestFalse(TEXT("no grace period after BeginPlay"), Actor->Caps->SendsFullCapabilityIds());
	Actor->Caps->RemoveCapability(Actor->Caps->FindCapability<UCapProbeCrumbC>());
	TestTrue(TEXT("a real change still starts the grace period"), Actor->Caps->SendsFullCapabilityIds());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequestOnlyGateTest, "Capabilities.Core.RequestOnlyGate", CapTests::Flags)
bool FCapTestsRequestOnlyGateTest::RunTest(const FString&)
{
	// A request-only capability whose predicate forgets WasActivationRequestedThisFrame() still activates only on
	// a request, whatever wakes it.
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Ability = Add<UCapProbeA>(Actor);
	Ability->SetRequestOnly(true);
	Ability->bWant = true; // ShouldActivate() { return HasAmmo(); }
	FTestWorld::Finish(Actor);
	W.Tick(3);
	TestFalse(TEXT("never activates without a request"), Ability->IsActive());
	TestEqual(TEXT("its predicate is not even asked"), Ability->ShouldActivateCalls, 0);
	Ability->RequestActivation();
	W.Tick();
	TestTrue(TEXT("a request activates it"), Ability->IsActive());

	// L7: the debug snapshot does not run game predicates.
	FTestWorld W2;
	ACapTestActor* Other = W2.Begin();
	UCapProbeA* Polled = Add<UCapProbeA>(Other);
	FTestWorld::Finish(Other);
	W2.Tick();
	const int32 Calls = Polled->ShouldActivateCalls;
	CapabilityDebug::Collect(W2.World);
	TestEqual(TEXT("Collect never calls ShouldActivate"), Polled->ShouldActivateCalls, Calls);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsHoldLimitTest, "Capabilities.Core.HoldLimit", CapTests::Flags)
bool FCapTestsHoldLimitTest::RunTest(const FString&)
{
	// Remote side: a crumb is held for the jitter buffer, but never longer than MaxHold.
	const double Now = 500.0;
	TestTrue(TEXT("due later within the hold limit: wait"), FCapabilityPlayback::ShouldHold(Now + 0.05 - 0.1, 0.0, 0.1, Now, 1.0));
	TestFalse(TEXT("due now: play"), FCapabilityPlayback::ShouldHold(Now - 0.1, 0.0, 0.1, Now, 1.0));
	TestFalse(TEXT("stamped 59 h ahead: play at once instead of holding the queue"), FCapabilityPlayback::ShouldHold(Now + 59.0 * 3600.0, 0.0, 0.1, Now, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsMovementModeTest, "Capabilities.Core.MovementMode", CapTests::Flags)
bool FCapTestsMovementModeTest::RunTest(const FString&)
{
	// What a client may put in a movement sample's mode.
	const uint8 Server = static_cast<uint8>(MOVE_Falling);
	auto Mode = [Server](uint8 In, bool bAllowCustom) { return static_cast<int32>(UCapabilityMovementTrail::SanitizeClientMode(In, Server, bAllowCustom)); };
	TestEqual(TEXT("walking passes"), Mode(MOVE_Walking, false), static_cast<int32>(MOVE_Walking));
	TestEqual(TEXT("out of range replaced by the server's mode"), Mode(200, false), static_cast<int32>(Server));
	TestEqual(TEXT("custom replaced unless allowed"), Mode(MOVE_Custom, false), static_cast<int32>(Server));
	TestEqual(TEXT("custom allowed"), Mode(MOVE_Custom, true), static_cast<int32>(MOVE_Custom));
	return true;
}

// ---------------------------------------------------------------------------------------------
// Benchmark
// ---------------------------------------------------------------------------------------------

namespace CapTests
{
	const TArray<UClass*>& BenchClasses()
	{
		static TArray<UClass*> Classes = {UCapBench0::StaticClass(), UCapBench1::StaticClass(), UCapBench2::StaticClass(),
			UCapBench3::StaticClass(), UCapBench4::StaticClass(), UCapBench5::StaticClass(), UCapBench6::StaticClass(),
			UCapBench7::StaticClass()};
		return Classes;
	}

	ACapTestActor* SpawnBenchActor(FTestWorld& W, UObject* BlockInstigator, int32 NumCaps)
	{
		static const ECapabilityTickGroup Groups[] = {ECapabilityTickGroup::Input, ECapabilityTickGroup::Movement,
			ECapabilityTickGroup::Gameplay, ECapabilityTickGroup::AfterGameplay};
		const FGameplayTag Tags[] = {Tag(TEXT("CapTest.Bench.A")), Tag(TEXT("CapTest.Bench.B")), Tag(TEXT("CapTest.Bench.C")), Tag(TEXT("CapTest.Bench.D"))};
		ACapTestActor* Actor = W.Begin();
		for (int32 I = 0; I < NumCaps; ++I)
		{
			UCapBench* Cap = Cast<UCapBench>(Actor->Caps->AddCapability(BenchClasses()[I]));
			Cap->Configure(Groups[I % 4], I, Tags[I % 4], Tag(TEXT("CapTest.Bench")));
			Cap->bWant = (I % 2) == 0; // half active, half polled every frame
		}
		FTestWorld::Finish(Actor);
		// Three unrelated blockers so every CanActivate walks a non-empty claim map.
		Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.State.Busy")), BlockInstigator);
		Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move.Dash")), BlockInstigator);
		Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Action.Fire")), BlockInstigator);
		return Actor;
	}

	void RunBench(FAutomationTestBase& Test, int32 NumActors, int32 NumCaps)
	{
		FTestWorld W;
		UObject* Instigator = NewObject<UCapProbeD>(GetTransientPackage());
		Instigator->AddToRoot();
		const double SpawnStart = FPlatformTime::Seconds();
		for (int32 I = 0; I < NumActors; ++I)
		{
			SpawnBenchActor(W, Instigator, NumCaps);
		}
		const double SpawnMs = (FPlatformTime::Seconds() - SpawnStart) * 1000.0;
		const int32 Total = W.System()->GetScheduledCapabilities().Num() + W.System()->GetNumPendingAdds();

		double T0 = FPlatformTime::Seconds();
		W.Tick();
		const double FirstMs = (FPlatformTime::Seconds() - T0) * 1000.0;
		W.Tick(10); // warm-up

		constexpr int32 Frames = 200;
		TArray<double> Samples;
		FSectionSum Sections;
		for (int32 F = 0; F < Frames; ++F)
		{
			T0 = FPlatformTime::Seconds();
			W.Tick();
			Samples.Add((FPlatformTime::Seconds() - T0) * 1000.0);
			Sections.Add(W.System());
		}
		Samples.Sort();
		double Sum = 0;
		for (double S : Samples)
		{
			Sum += S;
		}
		const double AvgMs = Sum / Frames;
		const double P95Ms = Samples[Frames * 95 / 100];

		// Churn: 1% of actors replaced every frame -> unregister (TArray::Remove) + full re-sort.
		const int32 Churn = FMath::Max(1, NumActors / 100);
		double ChurnTickSum = 0, ChurnMutSum = 0;
		constexpr int32 ChurnFrames = 30;
		for (int32 F = 0; F < ChurnFrames; ++F)
		{
			T0 = FPlatformTime::Seconds();
			for (int32 C = 0; C < Churn; ++C)
			{
				const int32 Index = (F * Churn + C) % W.Spawned.Num();
				W.Spawned[Index]->Destroy();
				W.Spawned.RemoveAtSwap(Index);
				SpawnBenchActor(W, Instigator, NumCaps);
			}
			ChurnMutSum += (FPlatformTime::Seconds() - T0) * 1000.0;
			T0 = FPlatformTime::Seconds();
			W.Tick();
			ChurnTickSum += (FPlatformTime::Seconds() - T0) * 1000.0;
		}

		T0 = FPlatformTime::Seconds();
		const FCapabilityDebugSnapshot Snap = CapabilityDebug::Collect(W.World);
		const double CollectMs = (FPlatformTime::Seconds() - T0) * 1000.0;

		T0 = FPlatformTime::Seconds();
		for (AActor* Actor : W.Spawned)
		{
			Actor->Destroy();
		}
		W.Spawned.Reset();
		const double TeardownMs = (FPlatformTime::Seconds() - T0) * 1000.0;

		const FString Line = FString::Printf(
			TEXT("BENCH actors=%d caps/actor=%d scheduled=%d | spawn=%.2fms first(sort)=%.3fms steady avg=%.3fms p95=%.3fms ns/cap=%.1f | churn %d/frame: spawn+destroy=%.3fms tick=%.3fms | debug Collect(%d rows)=%.2fms | destroy all=%.1fms"),
			NumActors, NumCaps, Total, SpawnMs, FirstMs, AvgMs, P95Ms, AvgMs * 1.0e6 / FMath::Max(1, Total), Churn,
			ChurnMutSum / ChurnFrames, ChurnTickSum / ChurnFrames, Snap.Rows.Num(), CollectMs, TeardownMs);
		UE_LOG(LogCapabilitiesTests, Display, TEXT("%s"), *Line);
		Test.AddInfo(Line);
		const FString SectionLine = Sections.Line(*FString::Printf(TEXT("bench %dx%d"), NumActors, NumCaps));
		UE_LOG(LogCapabilitiesTests, Display, TEXT("%s"), *SectionLine);
		Instigator->RemoveFromRoot();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsBenchTest, "Capabilities.Perf.Bench", CapTests::Flags)
bool FCapTestsBenchTest::RunTest(const FString&)
{
	RunBench(*this, 100, 8);
	RunBench(*this, 1000, 8);
	RunBench(*this, 5000, 8);
	return true;
}

namespace CapTests
{
	const TArray<UClass*>& BenchClasses20()
	{
		static TArray<UClass*> Classes = {UCapBench0::StaticClass(), UCapBench1::StaticClass(), UCapBench2::StaticClass(),
			UCapBench3::StaticClass(), UCapBench4::StaticClass(), UCapBench5::StaticClass(), UCapBench6::StaticClass(),
			UCapBench7::StaticClass(), UCapBench8::StaticClass(), UCapBench9::StaticClass(), UCapBench10::StaticClass(),
			UCapBench11::StaticClass(), UCapBench12::StaticClass(), UCapBench13::StaticClass(), UCapBench14::StaticClass(),
			UCapBench15::StaticClass(), UCapBench16::StaticClass(), UCapBench17::StaticClass(), UCapBench18::StaticClass(),
			UCapBench19::StaticClass()};
		return Classes;
	}

	struct FScaleBench
	{
		const TCHAR* Label = TEXT("");
		int32 Actors = 1000;
		int32 Caps = 20;
		/** Capabilities per actor that stay active (movement, camera, ...). */
		int32 AlwaysActive = 2;
		/** The rest: request-driven abilities. Polled every frame unless marked request-only. */
		bool bRequestOnly = false;
		/** Requests per actor per second, spread over the request-driven capabilities (each holds 0.2 s). */
		float RequestsPerActorPerSecond = 0.5f;
		/** Unrelated blockers per actor (stuns, states): every CanActivate walks them. */
		int32 Blocks = 0;
		/** Request-driven capabilities poll their predicate instead (bWant=false): the 0.3 way to write them. */
		bool bPollIdle = false;
		/** InactivePollInterval of the request-driven capabilities (0 = poll every frame; 0.6.7 row). */
		float PollInterval = 0.0f;
	};

	void RunScaleBench(FAutomationTestBase& Test, const FScaleBench& Cfg)
	{
		FTestWorld W;
		UObject* Instigator = NewObject<UCapTestInstigator>(GetTransientPackage());
		Instigator->AddToRoot();
		static const ECapabilityTickGroup Groups[] = {ECapabilityTickGroup::Input, ECapabilityTickGroup::Movement,
			ECapabilityTickGroup::Gameplay, ECapabilityTickGroup::AfterGameplay};
		const FGameplayTag Tags[] = {Tag(TEXT("CapTest.Bench.A")), Tag(TEXT("CapTest.Bench.B")), Tag(TEXT("CapTest.Bench.C")), Tag(TEXT("CapTest.Bench.D"))};
		TArray<FGameplayTag> BlockTags;
		for (int32 G = 0; G < 5; ++G)
		{
			for (int32 T = 0; T < 10; ++T)
			{
				BlockTags.Add(Tag(*FString::Printf(TEXT("CapTest.Block.G%d.T%d"), G, T)));
			}
		}

		TArray<TArray<UCapBench*>> PerActor;
		const double SpawnStart = FPlatformTime::Seconds();
		for (int32 A = 0; A < Cfg.Actors; ++A)
		{
			ACapTestActor* Actor = W.Begin();
			TArray<UCapBench*>& Caps = PerActor.AddDefaulted_GetRef();
			for (int32 I = 0; I < Cfg.Caps; ++I)
			{
				UCapBench* Cap = Cast<UCapBench>(Actor->Caps->AddCapability(BenchClasses20()[I]));
				Cap->Configure(Groups[I % 4], I, Tags[I % 4], Tag(TEXT("CapTest.Bench")));
				if (I < Cfg.AlwaysActive)
				{
					Cap->bWant = true;
				}
				else if (!Cfg.bPollIdle)
				{
					Cap->bUseRequest = true;
					Cap->SetRequestOnly(Cfg.bRequestOnly);
					Cap->SetPollInterval(Cfg.PollInterval);
				}
				Caps.Add(Cap);
			}
			FTestWorld::Finish(Actor);
			for (int32 B = 0; B < Cfg.Blocks; ++B)
			{
				Actor->Caps->BlockCapabilities(BlockTags[B % BlockTags.Num()], Instigator);
			}
		}
		const double SpawnMs = (FPlatformTime::Seconds() - SpawnStart) * 1000.0;
		const int32 Total = Cfg.Actors * Cfg.Caps;

		const int32 RequestDriven = Cfg.Caps - Cfg.AlwaysActive;
		double RequestBudget = 0.0;
		int32 RequestCursor = 0;
		auto IssueRequests = [&]() {
			if (RequestDriven <= 0 || Cfg.bPollIdle)
			{
				return;
			}
			RequestBudget += Cfg.Actors * Cfg.RequestsPerActorPerSecond * Dt;
			while (RequestBudget >= 1.0)
			{
				RequestBudget -= 1.0;
				const int32 ActorIndex = (RequestCursor * 7919) % Cfg.Actors;
				const int32 CapIndex = Cfg.AlwaysActive + (RequestCursor % RequestDriven);
				PerActor[ActorIndex][CapIndex]->RequestActivation();
				++RequestCursor;
			}
		};

		W.Tick();
		for (int32 F = 0; F < 30; ++F) // warm-up, request activity reaches its steady state
		{
			IssueRequests();
			W.Tick();
		}
		constexpr int32 Frames = 300;
		TArray<double> Samples;
		FSectionSum Sections;
		int64 ActiveSum = 0;
		for (int32 F = 0; F < Frames; ++F)
		{
			IssueRequests();
			const double T0 = FPlatformTime::Seconds();
			W.Tick();
			Samples.Add((FPlatformTime::Seconds() - T0) * 1000.0);
			Sections.Add(W.System());
			if (F % 50 == 0)
			{
				for (const TArray<UCapBench*>& Caps : PerActor)
				{
					for (const UCapBench* Cap : Caps)
					{
						ActiveSum += Cap->IsActive() ? 1 : 0;
					}
				}
			}
		}
		Samples.Sort();
		double Sum = 0;
		for (double S : Samples)
		{
			Sum += S;
		}
		const double AvgMs = Sum / Frames;
		const double P50Ms = Samples[Frames / 2];
		const double P95Ms = Samples[Frames * 95 / 100];
		const double ActiveAvg = ActiveSum / 6.0;
		const FString Line = FString::Printf(
			TEXT("SCALE %s: actors=%d caps/actor=%d total=%d active~%.0f (%.1f%%) blocks/actor=%d request_only=%d | spawn=%.1fms (%.1fus/actor) | tick avg=%.3fms p50=%.3fms p95=%.3fms ns/cap=%.1f"),
			Cfg.Label, Cfg.Actors, Cfg.Caps, Total, ActiveAvg, 100.0 * ActiveAvg / FMath::Max(1, Total), Cfg.Blocks,
			(Cfg.bRequestOnly && UCapBench::bHasRequestOnly) ? 1 : 0, SpawnMs, SpawnMs * 1000.0 / FMath::Max(1, Cfg.Actors), AvgMs, P50Ms, P95Ms,
			AvgMs * 1.0e6 / FMath::Max(1, Total));
		UE_LOG(LogCapabilitiesTests, Display, TEXT("%s"), *Line);
		Test.AddInfo(Line);
		UE_LOG(LogCapabilitiesTests, Display, TEXT("%s"), *Sections.Line(Cfg.Label));
		Instigator->RemoveFromRoot();
	}
}

namespace CapTests
{
	/**
	 * Composition churn on a large schedule: a background of Actors x 20 request-only capabilities (as Scale) while one
	 * short-lived actor with 3 capabilities (a projectile) is spawned every frame and the one spawned Lifetime frames ago
	 * is destroyed. Measures the schedule tick with and without the churn, and the spawn/destroy cost itself.
	 */
	void RunChurnBench(FAutomationTestBase& Test, int32 Actors, int32 SpawnsPerFrame)
	{
		FTestWorld W;
		static const ECapabilityTickGroup Groups[] = {ECapabilityTickGroup::Input, ECapabilityTickGroup::Movement,
			ECapabilityTickGroup::Gameplay, ECapabilityTickGroup::AfterGameplay};
		const FGameplayTag Tags[] = {Tag(TEXT("CapTest.Bench.A")), Tag(TEXT("CapTest.Bench.B")), Tag(TEXT("CapTest.Bench.C")), Tag(TEXT("CapTest.Bench.D"))};
		const FGameplayTag Bench = Tag(TEXT("CapTest.Bench"));
		for (int32 A = 0; A < Actors; ++A)
		{
			ACapTestActor* Actor = W.Begin();
			for (int32 I = 0; I < 20; ++I)
			{
				UCapBench* Cap = Cast<UCapBench>(Actor->Caps->AddCapability(BenchClasses20()[I]));
				Cap->Configure(Groups[I % 4], I, Tags[I % 4], Bench);
				if (I < 2)
				{
					Cap->bWant = true;
				}
				else
				{
					Cap->bUseRequest = true;
					Cap->SetRequestOnly(true);
				}
			}
			FTestWorld::Finish(Actor);
		}
		auto SpawnProjectile = [&]() {
			ACapTestActor* Actor = W.Begin();
			for (int32 I = 0; I < 3; ++I)
			{
				UCapBench* Cap = Cast<UCapBench>(Actor->Caps->AddCapability(BenchClasses20()[I]));
				Cap->Configure(Groups[(I + 1) % 4], I, Tags[(I + 1) % 4], Bench);
				Cap->bWant = I == 0;
			}
			FTestWorld::Finish(Actor);
			return Actor;
		};
		W.Tick(10);
		auto Average = [](TArray<double>& Samples) {
			double Sum = 0.0;
			for (const double S : Samples)
			{
				Sum += S;
			}
			Samples.Sort();
			return TPair<double, double>(Sum / FMath::Max(1, Samples.Num()), Samples.IsEmpty() ? 0.0 : Samples[Samples.Num() * 95 / 100]);
		};
		constexpr int32 Frames = 300;
		TArray<double> Steady;
		for (int32 F = 0; F < Frames; ++F)
		{
			const double T0 = FPlatformTime::Seconds();
			W.Tick();
			Steady.Add((FPlatformTime::Seconds() - T0) * 1000.0);
		}
		constexpr int32 Lifetime = 10;
		TArray<ACapTestActor*> Live;
		TArray<double> ChurnTick;
		TArray<double> ChurnMutation;
		for (int32 F = 0; F < Frames + Lifetime; ++F)
		{
			double T0 = FPlatformTime::Seconds();
			for (int32 S = 0; S < SpawnsPerFrame; ++S)
			{
				Live.Add(SpawnProjectile());
			}
			while (Live.Num() > Lifetime * SpawnsPerFrame)
			{
				Live[0]->Destroy();
				Live.RemoveAt(0);
			}
			const double MutationMs = (FPlatformTime::Seconds() - T0) * 1000.0;
			T0 = FPlatformTime::Seconds();
			W.Tick();
			if (F >= Lifetime)
			{
				ChurnMutation.Add(MutationMs);
				ChurnTick.Add((FPlatformTime::Seconds() - T0) * 1000.0);
			}
		}
		const TPair<double, double> SteadyMs = Average(Steady);
		const TPair<double, double> TickMs = Average(ChurnTick);
		const TPair<double, double> MutationMs = Average(ChurnMutation);
		const FString Line = FString::Printf(
			TEXT("CHURN bg=%dx20 request-only, %d spawn+destroy/frame (3 caps each) | steady tick avg=%.3fms p95=%.3fms | churn tick avg=%.3fms p95=%.3fms | spawn+destroy avg=%.3fms p95=%.3fms"),
			Actors, SpawnsPerFrame, SteadyMs.Key, SteadyMs.Value, TickMs.Key, TickMs.Value, MutationMs.Key, MutationMs.Value);
		UE_LOG(LogCapabilitiesTests, Display, TEXT("%s"), *Line);
		Test.AddInfo(Line);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsChurnTest, "Capabilities.Perf.Churn", CapTests::Flags)
bool FCapTestsChurnTest::RunTest(const FString&)
{
	RunChurnBench(*this, 1000, 1);
	RunChurnBench(*this, 1000, 4);
	RunChurnBench(*this, 5000, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsScaleTest, "Capabilities.Perf.Scale", CapTests::Flags)
bool FCapTestsScaleTest::RunTest(const FString&)
{
	// Same workload; only how idle request-driven capabilities are scheduled differs.
	FScaleBench Poll;
	Poll.Label = TEXT("1000x20 idle-polled");
	RunScaleBench(*this, Poll);
	FScaleBench RequestOnly = Poll;
	RequestOnly.Label = TEXT("1000x20 request-only");
	RequestOnly.bRequestOnly = true;
	RunScaleBench(*this, RequestOnly);
	FScaleBench Small = RequestOnly;
	Small.Label = TEXT("200x15 request-only");
	Small.Actors = 200;
	Small.Caps = 15;
	RunScaleBench(*this, Small);
	FScaleBench Big = RequestOnly;
	Big.Label = TEXT("5000x20 request-only");
	Big.Actors = 5000;
	RunScaleBench(*this, Big);
	// InactivePollInterval of 4 frames on the idle-polled workload: a quarter of the polls each frame (staggered, 0.6.7).
	FScaleBench Interval = Poll;
	Interval.Label = TEXT("1000x20 interval-polled 4f");
	Interval.PollInterval = 4.0f * Dt;
	RunScaleBench(*this, Interval);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsBlocksBenchTest, "Capabilities.Perf.Blocks", CapTests::Flags)
bool FCapTestsBlocksBenchTest::RunTest(const FString&)
{
	// Every idle capability polls (CanActivate runs for each), with 0 / 10 / 50 unrelated blockers per actor.
	for (const int32 Blocks : {0, 10, 50})
	{
		FScaleBench Cfg;
		Cfg.Label = Blocks == 0 ? TEXT("blocks-0") : Blocks == 10 ? TEXT("blocks-10") : TEXT("blocks-50");
		Cfg.bPollIdle = true;
		Cfg.Blocks = Blocks;
		RunScaleBench(*this, Cfg);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsWireSizeTest, "Capabilities.Perf.WireSize", CapTests::Flags)
bool FCapTestsWireSizeTest::RunTest(const FString&)
{
	// Typical batches as the RPC parameters cost them (payload struct type excluded, see MeasureWireBits).
	auto Crumb = [](uint32 Seq, ECapabilityCrumbKind Kind, double Time, FName Name, FGameplayTag CrumbTag, bool bPayload) {
		FCapabilityCrumb C;
		C.Seq = Seq;
		C.CapabilityId = Kind == ECapabilityCrumbKind::Block ? 0u : 0x9E3779B1u;
		C.WireIndex = Kind == ECapabilityCrumbKind::Block ? 0 : 4; // steady state: compact index (4th crumb capability)
		C.Kind = Kind;
		C.ControlTime = Time;
		C.Name = Name;
		C.Tag = CrumbTag;
		if (bPayload)
		{
			C.Payload = FInstancedStruct::Make(FCapTestPayload{17});
		}
		return C;
	};
	const double Base = 12345.678;
	struct FCase
	{
		const TCHAR* Label;
		FCapabilityCrumbBatch Batch;
	};
	TArray<FCase> Cases;
	{
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Label = TEXT("1 activation, no payload");
		Case.Batch.Epoch = 3;
		Case.Batch.bIndexed = true;
		Case.Batch.Crumbs.Add(Crumb(41, ECapabilityCrumbKind::Activate, Base, NAME_None, FGameplayTag(), false));
	}
	{
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Label = TEXT("1 activation + int payload");
		Case.Batch.Epoch = 3;
		Case.Batch.bIndexed = true;
		Case.Batch.Crumbs.Add(Crumb(41, ECapabilityCrumbKind::Activate, Base, NAME_None, FGameplayTag(), true));
	}
	{
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Label = TEXT("1 event 'Pulse' + int payload");
		Case.Batch.Epoch = 3;
		Case.Batch.bIndexed = true;
		Case.Batch.Crumbs.Add(Crumb(42, ECapabilityCrumbKind::Event, Base, TEXT("Pulse"), FGameplayTag(), true));
	}
	{
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Label = TEXT("1 net block");
		Case.Batch.Epoch = 3;
		Case.Batch.bIndexed = true;
		Case.Batch.Crumbs.Add(Crumb(43, ECapabilityCrumbKind::Block, Base, TEXT("ProbeStun"), Tag(TEXT("CapTest.Move.Dash")), false));
	}
	{
		FCase& Case = Cases.AddDefaulted_GetRef();
		Case.Label = TEXT("5 crumbs: activate, 3 events, deactivate");
		Case.Batch.Epoch = 3;
		Case.Batch.bIndexed = true;
		Case.Batch.PrevSeq = 40;
		Case.Batch.Crumbs.Add(Crumb(41, ECapabilityCrumbKind::Activate, Base, NAME_None, FGameplayTag(), true));
		for (uint32 I = 0; I < 3; ++I)
		{
			Case.Batch.Crumbs.Add(Crumb(42 + I, ECapabilityCrumbKind::Event, Base + 0.004 * (I + 1), TEXT("Pulse"), FGameplayTag(), true));
		}
		Case.Batch.Crumbs.Add(Crumb(45, ECapabilityCrumbKind::Deactivate, Base + 0.016, NAME_None, FGameplayTag(), false));
	}
	for (const FCase& Case : Cases)
	{
		const int32 Bits = Case.Batch.MeasureWireBits();
		const FString Line = FString::Printf(TEXT("WIRE %s: %d bits = %.1f bytes (%.1f bytes/crumb)"), Case.Label, Bits, Bits / 8.0,
			Bits / 8.0 / FMath::Max(1, Case.Batch.Crumbs.Num()));
		UE_LOG(LogCapabilitiesTests, Display, TEXT("%s"), *Line);
		AddInfo(Line);
		TestTrue(TEXT("measured"), Bits > 0);
	}
	return true;
}

#endif



