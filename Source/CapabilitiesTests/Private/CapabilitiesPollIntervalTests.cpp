// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// InactivePollInterval (0.6.7): between its poll frames an inactive capability dozes. It polls every N capability frames
// exactly, on its component's phase (actors spawned together poll on different frames), the schedule skips it untouched
// in between, and everything that wakes a sleeper ends the doze in the same frame an unthrottled twin decides in.

#include "CapabilitiesTestWorld.h"

#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

namespace CapPollTests
{
	FGameplayTag InJump() { return Tag(TEXT("CapTest.Input.Jump")); }
	FGameplayTag Armed() { return Tag(TEXT("CapTest.State.Armed")); }
	FGameplayTag Fire() { return Tag(TEXT("CapTest.Action.Fire")); }
	FGameplayTag Action() { return Tag(TEXT("CapTest.Action")); }

	void Press(ACapTestActor* Actor, FGameplayTag Input) { Actor->Input->HandleInputStarted(FInputActionValue(true), Input); }

	FString Serials(const TArray<uint64>& Values)
	{
		FString Out;
		for (const uint64 Value : Values)
		{
			Out += FString::Printf(TEXT("%llu "), Value);
		}
		return Out;
	}

	/** Frame gaps between consecutive asks, from the Skip-th ask on (the first poll comes in the capability's first slot). */
	TArray<uint64> Gaps(const TArray<uint64>& Asks, int32 Skip)
	{
		TArray<uint64> Out;
		for (int32 Index = FMath::Max(1, Skip); Index < Asks.Num(); ++Index)
		{
			Out.Add(Asks[Index] - Asks[Index - 1]);
		}
		return Out;
	}

	/** An unthrottled capability and its InactivePollInterval twin, each with an always-active driver earlier in the frame. */
	struct FTwin
	{
		ACapTestActor* Actor = nullptr;
		UCapProbeA* Driver = nullptr;
		UCapProbeB* Probe = nullptr;
	};

	FTwin MakeTwin(FTestWorld& W, float PollInterval)
	{
		FTwin T;
		T.Actor = W.Begin();
		T.Driver = Add<UCapProbeA>(T.Actor);
		T.Driver->Configure(ECapabilityTickGroup::Input, 0, {});
		T.Driver->bWant = true;
		T.Probe = Add<UCapProbeB>(T.Actor);
		T.Probe->Configure(ECapabilityTickGroup::Gameplay, 0, {Fire()});
		T.Probe->SetPollInterval(PollInterval);
		FTestWorld::Finish(T.Actor);
		return T;
	}

	void TestSameFrames(FAutomationTestBase& Test, const TCHAR* What, const FTwin& Polled, const FTwin& Dozing)
	{
		Test.TestEqual(FString::Printf(TEXT("%s: activation frames (unthrottled %s)"), What, *Serials(Polled.Probe->ActivationSerials)),
			Serials(Dozing.Probe->ActivationSerials), Serials(Polled.Probe->ActivationSerials));
		Test.TestEqual(FString::Printf(TEXT("%s: deactivation frames"), What), Serials(Dozing.Probe->DeactivationSerials),
			Serials(Polled.Probe->DeactivationSerials));
	}
}

using namespace CapPollTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapPollExactFramesTest, "Capabilities.Core.PollInterval.ExactFrames", CapTests::Flags)
bool FCapPollExactFramesTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Four = Add<UCapProbeA>(Actor);
	Four->SetPollInterval(4.0f * Dt);
	FTestWorld::Finish(Actor);
	W.Tick(41);
	TestEqual(TEXT("the first slot polls"), Four->AskSerials.Num() > 0 ? Four->AskSerials[0] : 0ull, 1ull);
	const TArray<uint64> FourGaps = Gaps(Four->AskSerials, 2);
	TestTrue(FString::Printf(TEXT("a 4-frame interval polls every 4 frames, never 5 (asks %s)"), *Serials(Four->AskSerials)),
		FourGaps.Num() >= 8 && !FourGaps.ContainsByPredicate([](uint64 Gap) { return Gap != 4; }));
	TestEqual(TEXT("frames 1, 4, 8 ... 40: eleven asks (phase 0)"), Four->AskSerials.Num(), 11);
	// Skipped frames ask nothing of the capability (the slot is not run), yet its idle time is exact.
	TestTrue(TEXT("dozing between poll frames"), Four->IsDozing());
	TestEqual(TEXT("counted as dozing"), W.System()->CountDozing(), 1);
	TestEqual(TEXT("and as awake (it is on the schedule)"), W.System()->CountAwake(), 1);
	TestTrue(TEXT("idle time is exact across skipped frames"), FMath::IsNearlyEqual(Four->GetDeactiveDuration(), 41.0f * Dt, 1.0e-4f));
	const int32 Asked = Four->ShouldActivateCalls;
	W.Tick(3);
	TestEqual(TEXT("frames 42 and 43 skip it, 44 polls"), Four->ShouldActivateCalls, Asked + 1);

	// The interval is seconds converted at the frame's delta: 0.1 s at 30 Hz is 3 frames; a frame or less polls every frame.
	FTestWorld W30;
	ACapTestActor* Slow = W30.Begin();
	UCapProbeA* Third = Add<UCapProbeA>(Slow);
	Third->SetPollInterval(0.1f);
	UCapProbeB* Every = Add<UCapProbeB>(Slow);
	Every->SetPollInterval(1.0f / 30.0f);
	FTestWorld::Finish(Slow);
	W30.Tick(31, 1.0f / 30.0f);
	const TArray<uint64> ThirdGaps = Gaps(Third->AskSerials, 2);
	TestTrue(FString::Printf(TEXT("0.1 s at 30 Hz polls every 3 frames (asks %s)"), *Serials(Third->AskSerials)),
		ThirdGaps.Num() >= 8 && !ThirdGaps.ContainsByPredicate([](uint64 Gap) { return Gap != 3; }));
	TestEqual(TEXT("an interval of one frame polls every frame"), Every->ShouldActivateCalls, 31);
	TestFalse(TEXT("and never dozes"), Every->IsDozing());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapPollStaggerTest, "Capabilities.Core.PollInterval.Stagger", CapTests::Flags)
bool FCapPollStaggerTest::RunTest(const FString&)
{
	// A hundred actors spawned in one frame, each polling every 4 frames: a quarter polls in every frame, never all at once.
	FTestWorld W;
	TArray<ACapTestActor*> Actors;
	TArray<UCapProbeA*> Probes;
	for (int32 Index = 0; Index < 100; ++Index)
	{
		ACapTestActor* Actor = W.Begin();
		UCapProbeA* Probe = Add<UCapProbeA>(Actor);
		Probe->SetPollInterval(4.0f * Dt);
		FTestWorld::Finish(Actor);
		Actors.Add(Actor);
		Probes.Add(Probe);
	}
	auto Asked = [&Probes]()
	{
		int32 Sum = 0;
		for (const UCapProbeA* Probe : Probes)
		{
			Sum += Probe->IsPendingRemoval() ? 0 : Probe->ShouldActivateCalls;
		}
		return Sum;
	};
	W.Tick();
	TestEqual(TEXT("every capability polls in its first slot"), Asked(), 100);
	TestEqual(TEXT("then all doze"), W.System()->CountDozing(), 100);
	FString PerFrame;
	bool bFlat = true;
	for (int32 Frame = 0; Frame < 40; ++Frame)
	{
		const int32 Before = Asked();
		W.Tick();
		const int32 Polls = Asked() - Before;
		PerFrame += FString::Printf(TEXT("%d "), Polls);
		bFlat &= Polls == 25;
	}
	TestTrue(FString::Printf(TEXT("25 polls in every frame (%s)"), *PerFrame), bFlat);
	for (int32 Index = 0; Index + 1 < Probes.Num(); ++Index)
	{
		if (Probes[Index]->AskSerials.Last() == Probes[Index + 1]->AskSerials.Last())
		{
			AddError(FString::Printf(TEXT("actors %d and %d, spawned in the same frame, poll in the same frame"), Index, Index + 1));
			break;
		}
	}

	// A block that compacts (half of it removed) keeps every remaining capability on its own poll frames.
	TArray<uint64> Residues;
	for (int32 Index = 1; Index < Probes.Num(); Index += 2)
	{
		Residues.Add(Probes[Index]->AskSerials.Last() % 4);
		Actors[Index - 1]->Caps->RemoveCapability(Probes[Index - 1]);
	}
	W.Tick(9);
	for (int32 Index = 1, Slot = 0; Index < Probes.Num(); Index += 2, ++Slot)
	{
		const TArray<uint64>& Asks = Probes[Index]->AskSerials;
		if (Asks.Last() % 4 != Residues[Slot] || Asks.Last() - Asks[Asks.Num() - 2] != 4)
		{
			AddError(FString::Printf(TEXT("actor %d moved off its poll frames after the compaction (asks %s)"), Index, *Serials(Asks)));
			break;
		}
	}
	TestEqual(TEXT("the removed half left the schedule"), W.System()->GetNumScheduled(), 50);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapPollWakeEndsDozeTest, "Capabilities.Core.PollInterval.WakeEndsDoze", CapTests::Flags)
bool FCapPollWakeEndsDozeTest::RunTest(const FString&)
{
	// Requests, Wake(), a wake tag and an input edge reach a dozing capability in the frame they reach an unthrottled one.
	FTestWorld W;
	FTwin Polled = MakeTwin(W, 0.0f);
	FTwin Dozing = MakeTwin(W, 8.0f * Dt);
	W.Tick(2);
	TestTrue(TEXT("the throttled twin dozes"), Dozing.Probe->IsDozing());
	auto Both = [&](TFunctionRef<void(FTwin&)> Do) { Do(Polled); Do(Dozing); };
	auto Idle = [&]() { W.Tick(3); TestTrue(TEXT("dozes again once idle"), Dozing.Probe->IsDozing()); };

	// A request between frames, and one from a capability earlier in the frame (served in that frame, 0.6.6).
	Both([](FTwin& T) { T.Probe->bUseRequest = true; T.Probe->RequestHold = 2.0f * Dt; T.Probe->RequestActivation(); });
	W.Tick();
	TestFalse(TEXT("a request ends the doze at once"), Dozing.Probe->IsDozing());
	TestEqual(TEXT("and activates"), Dozing.Probe->Activations, 1);
	W.Tick(3);
	Idle();
	Both([](FTwin& T) { T.Driver->TickHook = [&T]() { T.Probe->RequestActivation(); T.Driver->TickHook = nullptr; }; });
	W.Tick();
	TestEqual(TEXT("a request from earlier in the frame is served in that frame"), Dozing.Probe->Activations, 2);
	W.Tick(3);
	Idle();
	TestSameFrames(*this, TEXT("requests"), Polled, Dozing);

	// Wake(): state outside the wake sources (the unthrottled twin just polls it).
	Both([](FTwin& T) { T.Probe->bUseRequest = false; T.Probe->bWant = true; });
	Dozing.Probe->Wake();
	W.Tick();
	Both([](FTwin& T) { T.Probe->bWant = false; });
	W.Tick();
	Idle();
	TestSameFrames(*this, TEXT("Wake"), Polled, Dozing);

	// A wake tag edge.
	Dozing.Probe->AddWakeTag(Armed());
	UCapTestInstigator* Source = NewObject<UCapTestInstigator>(GetTransientPackage());
	Both([](FTwin& T) { T.Probe->bWant = true; });
	Dozing.Actor->Caps->AddActiveTag(Armed(), Source);
	W.Tick();
	Both([](FTwin& T) { T.Probe->bWant = false; });
	W.Tick();
	Idle();
	TestSameFrames(*this, TEXT("wake tag"), Polled, Dozing);

	// An input edge, in the frame it is stamped for.
	Dozing.Probe->AddWakeInputTag(InJump());
	Both([](FTwin& T) { T.Probe->ConsumeInputTag = InJump(); T.Probe->bOneShot = true; Press(T.Actor, InJump()); });
	W.Tick();
	Idle();
	TestSameFrames(*this, TEXT("input edge"), Polled, Dozing);
	TestEqual(TEXT("five activations each"), Dozing.Probe->Activations, 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapPollBlockersTest, "Capabilities.Core.PollInterval.BlockersAndActive", CapTests::Flags)
bool FCapPollBlockersTest::RunTest(const FString&)
{
	// A held capability keeps polling, so a release is seen at once; an active one never dozes, so a block or a lost
	// requirement ends it in the same frame as an unthrottled twin.
	FTestWorld W;
	FTwin Polled = MakeTwin(W, 0.0f);
	FTwin Dozing = MakeTwin(W, 8.0f * Dt);
	UCapTestInstigator* Source = NewObject<UCapTestInstigator>(GetTransientPackage());
	W.Tick(2);
	auto Both = [&](TFunctionRef<void(FTwin&)> Do) { Do(Polled); Do(Dozing); };

	Both([Source](FTwin& T) { T.Actor->Caps->BlockCapabilities(Action(), Source); T.Probe->bWant = true; });
	Dozing.Probe->Wake();
	W.Tick(3);
	TestEqual(TEXT("blocked: nobody activates"), Dozing.Probe->Activations + Polled.Probe->Activations, 0);
	TestFalse(TEXT("a blocked capability does not doze"), Dozing.Probe->IsDozing());
	const int32 Asked = Dozing.Probe->ShouldActivateCalls;
	Both([Source](FTwin& T) { T.Actor->Caps->UnblockCapabilities(Action(), Source); });
	W.Tick();
	TestEqual(TEXT("a release between frames activates it in the next slot"), Dozing.Probe->Activations, 1);
	TestEqual(TEXT("in one poll"), Dozing.Probe->ShouldActivateCalls, Asked + 1);
	TestSameFrames(*this, TEXT("release between frames"), Polled, Dozing);

	// Active: never dozing, and a block from earlier in the frame ends both in that frame.
	Both([](FTwin& T) { T.Probe->SetDeactivateWhenBlocked(true); });
	W.Tick(10);
	TestFalse(TEXT("an active capability never dozes"), Dozing.Probe->IsDozing());
	TestEqual(TEXT("and ticks every frame"), Dozing.Probe->Ticks, Polled.Probe->Ticks);
	Both([Source](FTwin& T) { T.Driver->TickHook = [&T, Source]() { T.Actor->Caps->BlockCapabilities(Action(), Source); T.Driver->TickHook = nullptr; }; });
	W.Tick();
	TestTrue(TEXT("the block ends it in the same frame"), !Dozing.Probe->IsActive() && Dozing.Probe->LastDeactivationBlocked());
	TestSameFrames(*this, TEXT("block while active"), Polled, Dozing);

	// A release from earlier in the frame, while held: seen in that frame's slot, as unthrottled.
	W.Tick(2);
	Both([Source](FTwin& T) { T.Driver->TickHook = [&T, Source]() { T.Actor->Caps->UnblockCapabilities(Action(), Source); T.Driver->TickHook = nullptr; }; });
	W.Tick();
	TestEqual(TEXT("a release inside the frame activates it in that frame"), Dozing.Probe->Activations, 2);
	TestSameFrames(*this, TEXT("release inside the frame"), Polled, Dozing);

	// A lost requirement ends it in the same frame.
	Both([Source](FTwin& T) { T.Actor->Caps->AddActiveTag(Armed(), Source); T.Probe->SetRequirements({Armed()}, {}, true); });
	W.Tick(2);
	Both([Source](FTwin& T) { T.Actor->Caps->RemoveActiveTag(Armed(), Source); });
	W.Tick();
	TestTrue(TEXT("a lost requirement ends it in the same frame"), !Dozing.Probe->IsActive() && Dozing.Probe->LastDeactivationRequirementsLost());
	TestSameFrames(*this, TEXT("requirement lost"), Polled, Dozing);
	W.Tick(2);
	TestTrue(TEXT("unmet and idle, it dozes again"), Dozing.Probe->IsDozing());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapPollDeterministicTest, "Capabilities.Core.PollInterval.Deterministic", CapTests::Flags)
bool FCapPollDeterministicTest::RunTest(const FString&)
{
	// The same spawns and the same scripted requests in two fresh worlds give the same poll and activation frames.
	auto Run = []()
	{
		FTestWorld W;
		TArray<UCapProbeA*> Polled;
		TArray<UCapProbeB*> Requested;
		for (int32 Index = 0; Index < 20; ++Index)
		{
			ACapTestActor* Actor = W.Begin();
			UCapProbeA* A = Add<UCapProbeA>(Actor);
			A->SetPollInterval(static_cast<float>(3 + Index % 3) * Dt);
			UCapProbeB* B = Add<UCapProbeB>(Actor);
			B->bUseRequest = true;
			B->RequestHold = 2.0f * Dt;
			B->SetPollInterval(5.0f * Dt);
			FTestWorld::Finish(Actor);
			Polled.Add(A);
			Requested.Add(B);
		}
		for (int32 Frame = 0; Frame < 120; ++Frame)
		{
			if (Frame % 7 == 0)
			{
				Requested[(Frame * 3) % Requested.Num()]->RequestActivation();
			}
			Polled[Frame % Polled.Num()]->bWant = Frame % 11 == 0;
			W.Tick();
		}
		FString Out;
		for (int32 Index = 0; Index < Polled.Num(); ++Index)
		{
			Out += FString::Printf(TEXT("[%s|%s|%s]"), *Serials(Polled[Index]->AskSerials), *Serials(Requested[Index]->AskSerials),
				*Serials(Requested[Index]->ActivationSerials));
		}
		return Out;
	};
	const FString First = Run();
	const FString Second = Run();
	TestTrue(TEXT("the run asked and activated something"), First.Len() > 200);
	TestEqual(TEXT("two runs poll and activate in the same frames"), Second, First);
	return true;
}

#endif
