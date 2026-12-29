// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// Regressions for lifecycle edges: late movement components, tuned instances, stale tag edges, re-registration,
// the side-effect-free CouldActivate and the opt-in test hooks.

#include "CapabilitiesTestWorld.h"

#include "Capabilities/CapabilityTagClaims.h"
#include "Capabilities/CapabilityTestHooks.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

namespace CapLifecycleTests
{
	bool HasPrerequisiteOn(const UActorComponent& Component, const UObject* Target)
	{
		for (const FTickPrerequisite& Prerequisite : const_cast<UActorComponent&>(Component).PrimaryComponentTick.GetPrerequisites())
		{
			if (Prerequisite.PrerequisiteObject.Get() == Target)
			{
				return true;
			}
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsLateMovementTest, "Capabilities.Core.Lifecycle.MovementAddedLater", CapTests::Flags)
bool FCapTestsLateMovementTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	Add<UCapProbeA>(Actor);
	FTestWorld::Finish(Actor);
	W.Tick(2);

	UProjectileMovementComponent* Movement = NewObject<UProjectileMovementComponent>(Actor);
	Movement->RegisterComponent();
	W.Tick();
	TestTrue(TEXT("a movement component added after the first search waits for the PrePhysics phase"),
		CapLifecycleTests::HasPrerequisiteOn(*Movement, W.System()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsInstancedWinsTest, "Capabilities.Core.Lifecycle.InstancedWinsOverDefault", CapTests::Flags)
bool FCapTestsInstancedWinsTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Tuned = NewObject<UCapProbeA>(Actor->Caps);
	Tuned->RequestHold = 3.0f;
	Actor->Caps->DefaultCapabilities.Add(UCapProbeA::StaticClass());
	Actor->Caps->InstancedCapabilities.Add(Tuned);
	FTestWorld::Finish(Actor);
	TestTrue(TEXT("the tuned instance is the composed capability"), Actor->Caps->FindCapability<UCapProbeA>() == Tuned);
	TestEqual(TEXT("one capability of the class"), Actor->Caps->GetCapabilities().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsStaleClearedEdgeTest, "Capabilities.Core.Lifecycle.NoStaleClearedEdge", CapTests::Flags)
bool FCapTestsStaleClearedEdgeTest::RunTest(const FString&)
{
	UCapTestInstigator* Leaver = NewObject<UCapTestInstigator>(GetTransientPackage());
	UCapTestInstigator* Listener = NewObject<UCapTestInstigator>(GetTransientPackage());
	FCapabilityTagClaims Claims;
	const FGameplayTag Dash = Tag(TEXT("CapTest.Move.Dash"));
	const FGameplayTag Fire = Tag(TEXT("CapTest.Action.Fire"));
	Claims.AddActive(Dash, Leaver);
	Claims.AddActive(Fire, Leaver);

	TArray<FGameplayTag> Cleared;
	AddExpectedMessage(TEXT("left residual"), EAutomationExpectedErrorFlags::Contains, 2);
	Claims.RemoveAllBy(Leaver, TEXT("test"), [&](FGameplayTag Gone) {
		Cleared.Add(Gone);
		// The first falling edge's listener claims the other tag again.
		Claims.AddActive(Gone == Dash ? Fire : Dash, Listener);
	});
	TestEqual(TEXT("only the first edge fires; the reclaimed tag sends no stale fall"), Cleared.Num(), 1);
	TestEqual(TEXT("the reclaimed tag is published"), Claims.HasActiveTag(Dash) || Claims.HasActiveTag(Fire), true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsReRegisterOrderTest, "Capabilities.Core.Lifecycle.NewPlayRegistersAfterOthers", CapTests::Flags)
bool FCapTestsReRegisterOrderTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* First = W.Begin();
	// Authored instances survive a replay; runtime-added capabilities do not.
	UCapProbeA* Early = NewObject<UCapProbeA>(First->Caps);
	First->Caps->InstancedCapabilities.Add(Early);
	FTestWorld::Finish(First);
	ACapTestActor* Second = W.Begin();
	UCapProbeA* Later = Add<UCapProbeA>(Second);
	FTestWorld::Finish(Second);
	W.Tick();
	TestTrue(TEXT("registration order"), Early->GetRegisterOrder() < Later->GetRegisterOrder());

	// A streamed level hidden and shown again: the component ends play and begins it once more.
	First->Caps->EndPlay(EEndPlayReason::RemovedFromWorld);
	W.Tick();
	First->Caps->BeginPlay();
	W.Tick();
	TestTrue(TEXT("a new play appends after capabilities already scheduled"), Early->GetRegisterOrder() > Later->GetRegisterOrder());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsCouldActivatePureTest, "Capabilities.Core.Lifecycle.CouldActivateIsBlockersOnly", CapTests::Flags)
bool FCapTestsCouldActivatePureTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Actor);
	FTestWorld::Finish(Actor);
	const int32 CallsBefore = Probe->ShouldActivateCalls;
	TestTrue(TEXT("unblocked"), Probe->CouldActivate());
	TestEqual(TEXT("CouldActivate never runs ShouldActivate"), Probe->ShouldActivateCalls, CallsBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsHooksOptInTest, "Capabilities.Core.Lifecycle.TestHooksNeedTheFlag", CapTests::Flags)
bool FCapTestsHooksOptInTest::RunTest(const FString&)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("CapTestHooks")))
	{
		AddInfo(TEXT("-CapTestHooks is on this command line; nothing to check."));
		return true;
	}
	TestFalse(TEXT("hooks are off without -CapTestHooks"), CapabilityTestHooks::AreEnabled());
	TestTrue(TEXT("no travel url"), CapabilityTestHooks::GetTravelUrl().IsEmpty());
	TestEqual(TEXT("no quit time"), CapabilityTestHooks::GetQuitAfter(), 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsReplayWorksTest, "Capabilities.Core.Lifecycle.NewPlayAddsRegistersUpdates", CapTests::Flags)
bool FCapTestsReplayWorksTest::RunTest(const FString&)
{
	// A component that begins play again after EndPlay (a streamed level shown again) composes its authored
	// capabilities, registers and updates them, and accepts runtime adds. EndPlay used to leave it marked as ending.
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Authored = NewObject<UCapProbeA>(Actor->Caps);
	Authored->bWant = true;
	Actor->Caps->InstancedCapabilities.Add(Authored);
	FTestWorld::Finish(Actor);
	W.Tick();
	TestEqual(TEXT("first play activates"), Authored->Activations, 1);

	Actor->Caps->EndPlay(EEndPlayReason::RemovedFromWorld);
	W.Tick();
	TestEqual(TEXT("EndPlay deactivates"), Authored->Deactivations, 1);
	Actor->Caps->BeginPlay();
	TestFalse(TEXT("no longer ending play"), Actor->Caps->IsEndingPlay());
	TestTrue(TEXT("the authored capability is composed again"), Actor->Caps->FindCapability<UCapProbeA>() == Authored);
	UCapProbeB* Added = Add<UCapProbeB>(Actor);
	TestNotNull(TEXT("runtime adds are accepted"), Added);
	const int32 TicksBefore = Authored->Ticks;
	W.Tick();
	TestEqual(TEXT("and activates again"), Authored->Activations, 2);
	TestEqual(TEXT("and ticks"), Authored->Ticks, TicksBefore + 1);
	TestTrue(TEXT("the runtime add is updated"), Added && Added->ShouldActivateCalls > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsUnregisterAfterDeinitTest, "Capabilities.Core.Lifecycle.UnregisterAfterDeinitialize", CapTests::Flags)
bool FCapTestsUnregisterAfterDeinitTest::RunTest(const FString&)
{
	// A world torn down without EndPlay deinitializes the system first; capabilities unregistered afterwards
	// (at GC) must not index the emptied schedule.
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Actor);
	Probe->bWant = true;
	FTestWorld::Finish(Actor);
	W.Tick();
	UCapabilitySystem* System = W.System();
	TestEqual(TEXT("scheduled before the teardown"), System->GetNumScheduled(), 1);

	W.DestroyWithoutEndPlay();
	TestEqual(TEXT("Deinitialize emptied the schedule"), System->GetNumScheduled(), 0);
	System->UnregisterCapability(Probe);
	System->UnregisterComponent(Actor->Caps);
	TestTrue(TEXT("the late unregister is accepted"), Probe->IsPendingRemoval());
	TestTrue(TEXT("and leaves nothing scheduled"), System->GetScheduledCapabilities().IsEmpty());
	return true;
}

#endif
