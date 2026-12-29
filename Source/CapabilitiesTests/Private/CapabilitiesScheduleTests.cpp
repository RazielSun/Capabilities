// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// The schedule: one capability's lifecycle, global order across actors and phases, composition changes made from
// capability callbacks, the one-frame activation request and the re-entrant tick guard.

#include "CapabilitiesTestWorld.h"

#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsLifecycleActivateTest, "Capabilities.Core.Lifecycle.ActivateTickDuration", CapTests::Flags)
bool FCapTestsLifecycleActivateTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Actor);
	FTestWorld::Finish(Actor);
	W.System()->TickCapabilities(0.25f);
	TestFalse(TEXT("inactive while ShouldActivate is false"), Probe->IsActive());
	Probe->bWant = true;
	W.System()->TickCapabilities(0.25f);
	TestEqual(TEXT("one activation"), Probe->Activations, 1);
	TestEqual(TEXT("ticks in the frame it activates"), Probe->Ticks, 1);
	TestTrue(TEXT("active duration is the frame's delta"), FMath::IsNearlyEqual(Probe->GetActiveDuration(), 0.25f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsLifecycleOneShotTest, "Capabilities.Core.Lifecycle.OneShot", CapTests::Flags)
bool FCapTestsLifecycleOneShotTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Actor);
	Probe->bWant = true;
	Probe->bOneShot = true;
	FTestWorld::Finish(Actor);
	W.System()->TickCapabilities(0.25f);
	TestEqual(TEXT("activates"), Probe->Activations, 1);
	TestEqual(TEXT("and deactivates in the same frame"), Probe->Deactivations, 1);
	TestEqual(TEXT("without an active tick"), Probe->Ticks, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsOrderingRegistrationTest, "Capabilities.Core.Ordering.RegistrationAndGroup", CapTests::Flags)
bool FCapTestsOrderingRegistrationTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Movement = Add<UCapProbeA>(Actor);
	Movement->Configure(ECapabilityTickGroup::Movement, 0, {});
	Movement->bWant = true;
	FTestWorld::Finish(Actor);
	W.Tick();
	TestTrue(TEXT("a registration order is assigned"), Movement->GetRegisterOrder() > 0);
	TestEqual(TEXT("a Movement-group capability ticks"), Movement->Ticks, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsOrderingAcrossActorsTest, "Capabilities.Core.Ordering.PhaseOrderAcrossActors", CapTests::Flags)
bool FCapTestsOrderingAcrossActorsTest::RunTest(const FString&)
{
	// Left registers first but sits in the later group; the global schedule still runs Right's earlier group first.
	FTestWorld W;
	TArray<FString> Log;
	ACapTestActor* Left = W.Begin();
	UCapProbeA* LeftGameplay = Add<UCapProbeA>(Left);
	LeftGameplay->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	ACapTestActor* Right = W.Begin();
	UCapProbeB* RightMovement = Add<UCapProbeB>(Right);
	RightMovement->Configure(ECapabilityTickGroup::Movement, 0, {});
	for (UCapProbe* Probe : TArray<UCapProbe*>{LeftGameplay, RightMovement})
	{
		Probe->bWant = true;
		Probe->OrderLog = &Log;
	}
	FTestWorld::Finish(Left);
	FTestWorld::Finish(Right);
	W.Tick();
	TestTrue(TEXT("Left registered first"), LeftGameplay->GetRegisterOrder() < RightMovement->GetRegisterOrder());
	TestEqual(TEXT("the earlier group runs first, whatever the actor"), FString::Join(Log, TEXT(",")), FString(TEXT("CapProbeB,CapProbeA")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsOrderingEqualKeyTest, "Capabilities.Core.Ordering.EqualKeyFollowsRegistration", CapTests::Flags)
bool FCapTestsOrderingEqualKeyTest::RunTest(const FString&)
{
	FTestWorld W;
	TArray<FString> Log;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* First = Add<UCapProbeA>(Actor);
	UCapProbeB* Second = Add<UCapProbeB>(Actor);
	for (UCapProbe* Probe : TArray<UCapProbe*>{First, Second})
	{
		Probe->Configure(ECapabilityTickGroup::Gameplay, 0, {});
		Probe->bWant = true;
		Probe->OrderLog = &Log;
	}
	FTestWorld::Finish(Actor);
	W.Tick();
	TestTrue(TEXT("registration order"), First->GetRegisterOrder() < Second->GetRegisterOrder());
	TestEqual(TEXT("equal group and order: registration decides"), FString::Join(Log, TEXT(",")), FString(TEXT("CapProbeA,CapProbeB")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsMutationForeignTest, "Capabilities.Core.Mutation.RemoveForeignDoesNothing", CapTests::Flags)
bool FCapTestsMutationForeignTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Left = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Left);
	FTestWorld::Finish(Left);
	ACapTestActor* Right = W.Begin();
	FTestWorld::Finish(Right);
	AddExpectedMessage(TEXT("not owned by"), EAutomationExpectedErrorFlags::Contains, 1);
	Right->Caps->RemoveCapability(Probe);
	TestTrue(TEXT("the owner keeps its capability"), Left->Caps->FindCapability<UCapProbeA>() == Probe);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsMutationAddInCallbackTest, "Capabilities.Core.Mutation.AddInCallbackTicksNextFrame", CapTests::Flags)
bool FCapTestsMutationAddInCallbackTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Adder = Add<UCapProbeA>(Actor);
	Adder->bWant = true;
	Adder->AddOnActivate = UCapProbeB::StaticClass();
	FTestWorld::Finish(Actor);
	W.Tick();
	UCapProbeB* Added = Actor->Caps->FindCapability<UCapProbeB>();
	if (!TestNotNull(TEXT("added from OnActivated: composed at once"), Added))
	{
		return false;
	}
	TestEqual(TEXT("but not updated in that frame"), Added->ShouldActivateCalls, 0);
	TestEqual(TEXT("so not activated in it"), Added->Activations, 0);
	Added->bWant = true;
	Added->bOneShot = true;
	W.Tick();
	TestEqual(TEXT("updated from the next frame"), Added->Activations, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsMutationRemoveBeforeTurnTest, "Capabilities.Core.Mutation.RemoveBeforeTurnSkipsFrame", CapTests::Flags)
bool FCapTestsMutationRemoveBeforeTurnTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* First = Add<UCapProbeA>(Actor);
	UCapProbeB* Second = Add<UCapProbeB>(Actor);
	First->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	Second->Configure(ECapabilityTickGroup::Gameplay, 1, {});
	First->bWant = true;
	Second->bWant = true;
	First->RemoveOnActivate = Second;
	FTestWorld::Finish(Actor);
	W.Tick();
	TestEqual(TEXT("removed before its slot: never activates"), Second->Activations, 0);
	TestTrue(TEXT("and is pending removal"), Second->IsPendingRemoval());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsMutationSelfRemoveTest, "Capabilities.Core.Mutation.SelfRemoveGetsNoTick", CapTests::Flags)
bool FCapTestsMutationSelfRemoveTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Actor);
	Probe->bWant = true;
	Probe->RemoveOnActivate = Probe;
	FTestWorld::Finish(Actor);
	W.Tick();
	TestEqual(TEXT("activated"), Probe->Activations, 1);
	TestEqual(TEXT("removal deactivates"), Probe->Deactivations, 1);
	TestEqual(TEXT("no active tick after its removal"), Probe->Ticks, 0);
	TestFalse(TEXT("inactive"), Probe->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsMutationOwnerDestroyTest, "Capabilities.Core.Mutation.OwnerDestroyedInActivation", CapTests::Flags)
bool FCapTestsMutationOwnerDestroyTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Actor);
	Probe->bWant = true;
	Probe->bDestroyOwnerOnActivate = true;
	FTestWorld::Finish(Actor);
	W.Tick();
	TestEqual(TEXT("activated"), Probe->Activations, 1);
	TestEqual(TEXT("the owner's EndPlay deactivates"), Probe->Deactivations, 1);
	TestFalse(TEXT("inactive"), Probe->IsActive());
	TestTrue(TEXT("schedule empty"), W.System()->GetScheduledCapabilities().IsEmpty());
	W.Tick(); // the post-flush schedule is already empty; a later tick must not trip on it
	TestTrue(TEXT("still empty"), W.System()->GetScheduledCapabilities().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequestPulseInFrameTest, "Capabilities.Core.RequestPulse.PendingRequestKeepsItsFrame", CapTests::Flags)
bool FCapTestsRequestPulseInFrameTest::RunTest(const FString&)
{
	// A request for this frame must survive a second request made inside the frame for the next one. With one slot the
	// second overwrote the first and the capability fired a frame late. Since 0.6.6 only a request made after the
	// ability's slot targets the next frame (one made before it is served in the same frame:
	// Capabilities.Core.Wake.SameFrameRequest), so the requester ticks after the ability.
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Requester = Add<UCapProbeA>(Actor);
	UCapProbeB* Ability = Add<UCapProbeB>(Actor);
	Requester->Configure(ECapabilityTickGroup::AfterGameplay, 0, {});
	Ability->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	Ability->bUseRequest = true;
	Ability->RequestHold = 0.0f; // one frame per request: activates and deactivates in the same update
	FTestWorld::Finish(Actor);
	W.Tick();
	Requester->bWant = true;
	Requester->RequestOnTick = Ability;
	Ability->RequestActivation(); // due next frame; the AfterGameplay group asks again inside that frame
	W.Tick();
	TestEqual(TEXT("activates in the frame it was requested for"), Ability->Activations, 1);
	Requester->RequestOnTick = nullptr;
	W.Tick();
	TestEqual(TEXT("the in-frame request is its own pulse a frame later"), Ability->Activations, 2);
	W.Tick(3);
	TestEqual(TEXT("and nothing more"), Ability->Activations, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequestPulseBlockedTest, "Capabilities.Core.RequestPulse.BlockedExpiresNeverLate", CapTests::Flags)
bool FCapTestsRequestPulseBlockedTest::RunTest(const FString&)
{
	// The request is a one-frame pulse: blocked in its frame, it expires and never fires after the unblock.
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Ability = Add<UCapProbeA>(Actor);
	Ability->Configure(ECapabilityTickGroup::Gameplay, 0, {Tag(TEXT("CapTest.Action.Fire"))});
	Ability->bUseRequest = true;
	FTestWorld::Finish(Actor);
	W.Tick();
	Ability->RequestActivation();
	Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Action")), Actor);
	W.Tick();
	TestFalse(TEXT("blocked in its frame"), Ability->IsActive());
	Actor->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Action")), Actor);
	W.Tick(3);
	TestEqual(TEXT("never fires late"), Ability->Activations, 0);
	return true;
}

namespace CapScheduleTests
{
	/** An ensure logs a banner, the condition, a stack and blank lines; ensures fire once per process, so any count. */
	void IgnoreEnsureNoise(FAutomationTestBase& Test)
	{
		for (const TCHAR* Line : {TEXT("cannot tick reentrantly"), TEXT("Ensure condition failed"), TEXT("Handled ensure"), TEXT("Stack:"), TEXT("[Callstack]")})
		{
			Test.AddExpectedMessagePlain(Line, ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1);
		}
		Test.AddExpectedMessagePlain(TEXT(""), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Exact, -1);
		Test.AddExpectedMessagePlain(TEXT("Script Stack"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsTickGuardTest, "Capabilities.Core.TickGuard.ReentrantTickRefused", CapTests::Flags)
bool FCapTestsTickGuardTest::RunTest(const FString&)
{
	// A tick from inside a tick runs nothing, from a capability callback and from a claim-pruning listener.
	CapScheduleTests::IgnoreEnsureNoise(*this);
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Actor);
	Probe->bWant = true;
	FTestWorld::Finish(Actor);
	W.Tick();
	Probe->bTickSystemOnTick = true;
	uint64 Serial = W.System()->GetFrameSerial();
	W.Tick();
	Probe->bTickSystemOnTick = false;
	TestEqual(TEXT("from TickActive: one frame"), W.System()->GetFrameSerial(), Serial + 1);
	TestEqual(TEXT("and one tick"), Probe->Ticks, 2);

	UCapTestInstigator* Temp = NewObject<UCapTestInstigator>(GetTransientPackage());
	Actor->Caps->AddActiveTag(Tag(TEXT("CapTest.State.Busy")), Temp);
	int32 Listened = 0;
	Actor->Caps->OnActiveTagChanged.AddLambda([&W, &Listened](FGameplayTag, bool bActive) {
		Listened += bActive ? 0 : 1;
		W.System()->TickCapabilities(Dt);
	});
	Temp->MarkAsGarbage();
	AddExpectedMessage(TEXT("Pruned stale active tag claim"), EAutomationExpectedErrorFlags::Contains, 1);
	Serial = W.System()->GetFrameSerial();
	W.Tick(); // PrePhysics prunes the claim -> listener ticks the system
	TestEqual(TEXT("the listener ran"), Listened, 1);
	TestEqual(TEXT("from a pruning listener: one frame"), W.System()->GetFrameSerial(), Serial + 1);
	TestEqual(TEXT("and one tick"), Probe->Ticks, 3);
	return true;
}

#endif
