// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// Capabilities.Perf.Stress: worst cases a real game reaches, beyond the steady benches of Scale, Blocks and Bench.
// Every case logs "STRESS <label>: ... tick avg p50 p95" and a "PHASES <label>:" line (ms per frame by schedule
// section). Nothing is asserted but that the workload ran (activations happened): the numbers are for comparison.

#include "CapabilitiesPerfSections.h"
#include "CapabilitiesTestWorld.h"

#include "Capabilities/CapabilityComponent.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS


namespace CapTests
{
	const TArray<UClass*>& StressClasses()
	{
		static TArray<UClass*> Classes = {UCapStress0::StaticClass(), UCapStress1::StaticClass(), UCapStress2::StaticClass(),
			UCapStress3::StaticClass(), UCapStress4::StaticClass(), UCapStress5::StaticClass(), UCapStress6::StaticClass(),
			UCapStress7::StaticClass(), UCapStress8::StaticClass(), UCapStress9::StaticClass(), UCapStress10::StaticClass(),
			UCapStress11::StaticClass(), UCapStress12::StaticClass(), UCapStress13::StaticClass(), UCapStress14::StaticClass(),
			UCapStress15::StaticClass(), UCapStress16::StaticClass(), UCapStress17::StaticClass(), UCapStress18::StaticClass(),
			UCapStress19::StaticClass()};
		return Classes;
	}

	struct FStressCase
	{
		const TCHAR* Label = TEXT("");
		int32 Actors = 1000;
		int32 Caps = 20;
		/** First capabilities per actor that stay active; they block and publish a tag each when bActiveClaims. */
		int32 AlwaysActive = 2;
		/** The rest are request-driven: asleep while idle, or polled every frame (bWant=false) when false. */
		bool bRequestOnly = true;
		/** Requirements on every request-driven capability: needs Stress.Alive (published), refuses Stress.Stunned. */
		bool bRequirements = false;
		/** Per frame, this share of actors toggles Stress.Stunned (a publish edge: every requirement verdict is stale). */
		float PublishChurn = 0.0f;
		/** Unrelated blockers per actor, each from its own instigator object. */
		int32 Blocks = 0;
		/** Per frame, this share of actors claims or releases one more blocker (every blocker verdict is stale). */
		float BlockChurn = 0.0f;
		/** Active capabilities block and publish while active (claims made by capabilities, many instigators). */
		bool bActiveClaims = false;
		/** Requests per actor per second, spread over the request-driven capabilities. */
		float RequestsPerActorPerSecond = 0.5f;
		/** Every this many frames every actor requests all its request-driven capabilities in one frame (0 = never). */
		int32 BurstEvery = 0;
	};

	struct FStressWorld
	{
		FTestWorld W;
		TArray<ACapTestActor*> Actors;
		TArray<TArray<UCapStress*>> Caps;
		/** Instigators of the unrelated blockers (rooted for the run). */
		TArray<UObject*> Instigators;
		TArray<FGameplayTag> BlockTags;
		FGameplayTag Alive, Stunned;

		explicit FStressWorld(const FStressCase& Cfg)
		{
			Alive = Tag(TEXT("CapTest.Stress.Alive"));
			Stunned = Tag(TEXT("CapTest.Stress.Stunned"));
			for (int32 G = 0; G < 5; ++G)
			{
				for (int32 T = 0; T < 10; ++T)
				{
					BlockTags.Add(Tag(*FString::Printf(TEXT("CapTest.Block.G%d.T%d"), G, T)));
				}
			}
			for (int32 I = 0; I < 8; ++I)
			{
				UObject* Instigator = NewObject<UCapTestInstigator>(GetTransientPackage());
				Instigator->AddToRoot();
				Instigators.Add(Instigator);
			}
			for (int32 A = 0; A < Cfg.Actors; ++A)
			{
				Spawn(Cfg);
			}
		}

		~FStressWorld()
		{
			for (UObject* Instigator : Instigators)
			{
				Instigator->RemoveFromRoot();
			}
		}

		void Spawn(const FStressCase& Cfg)
		{
			static const ECapabilityTickGroup Groups[] = {ECapabilityTickGroup::Input, ECapabilityTickGroup::Movement,
				ECapabilityTickGroup::Gameplay, ECapabilityTickGroup::AfterGameplay};
			const FGameplayTag Tags[] = {Tag(TEXT("CapTest.Bench.A")), Tag(TEXT("CapTest.Bench.B")), Tag(TEXT("CapTest.Bench.C")), Tag(TEXT("CapTest.Bench.D"))};
			const FGameplayTag States[] = {Tag(TEXT("CapTest.Stress.State.A")), Tag(TEXT("CapTest.Stress.State.B"))};
			ACapTestActor* Actor = W.Begin();
			TArray<UCapStress*>& Own = Caps.AddDefaulted_GetRef();
			for (int32 I = 0; I < Cfg.Caps; ++I)
			{
				UCapStress* Cap = Cast<UCapStress>(Actor->Caps->AddCapability(StressClasses()[I]));
				if (!Cap)
				{
					continue;
				}
				Cap->Configure(Groups[I % 4], I, Tags[I % 4], Tag(TEXT("CapTest.Bench")));
				if (I < Cfg.AlwaysActive)
				{
					Cap->bWant = true;
				}
				else
				{
					Cap->bUseRequest = true;
					Cap->SetRequestOnly(Cfg.bRequestOnly);
					if (Cfg.bRequirements)
					{
						Cap->SetRequirements({Alive}, {Stunned});
					}
				}
				if (Cfg.bActiveClaims)
				{
					Cap->BlockWhileActive = BlockTags[I % BlockTags.Num()];
					Cap->PublishWhileActive = States[I % 2];
				}
				Own.Add(Cap);
			}
			FTestWorld::Finish(Actor);
			Actor->Caps->AddActiveTag(Alive, Instigators[0]);
			for (int32 B = 0; B < Cfg.Blocks; ++B)
			{
				Actor->Caps->BlockCapabilities(BlockTags[B % BlockTags.Num()], Instigators[1 + B % (Instigators.Num() - 1)]);
			}
			Actors.Add(Actor);
		}
	};

	void RunStress(FAutomationTestBase& Test, const FStressCase& Cfg)
	{
		FStressWorld S(Cfg);
		const int32 RequestDriven = Cfg.Caps - Cfg.AlwaysActive;
		double RequestBudget = 0.0;
		int32 Cursor = 0;
		int32 Frame = 0;
		auto Drive = [&]() {
			++Frame;
			RequestBudget += Cfg.Actors * Cfg.RequestsPerActorPerSecond * Dt;
			while (RequestBudget >= 1.0 && RequestDriven > 0)
			{
				RequestBudget -= 1.0;
				S.Caps[(Cursor * 7919) % Cfg.Actors][Cfg.AlwaysActive + Cursor % RequestDriven]->RequestActivation();
				++Cursor;
			}
			if (Cfg.BurstEvery > 0 && Frame % Cfg.BurstEvery == 0)
			{
				for (const TArray<UCapStress*>& Own : S.Caps)
				{
					for (int32 I = Cfg.AlwaysActive; I < Own.Num(); ++I)
					{
						Own[I]->RequestActivation();
					}
				}
			}
			const int32 Publishers = FMath::RoundToInt(Cfg.Actors * Cfg.PublishChurn);
			for (int32 P = 0; P < Publishers; ++P)
			{
				UCapabilityComponent* Caps = S.Actors[(Frame * Publishers + P) % Cfg.Actors]->Caps;
				if (Caps->HasActiveTag(S.Stunned))
				{
					Caps->RemoveActiveTag(S.Stunned, S.Instigators[0]);
				}
				else
				{
					Caps->AddActiveTag(S.Stunned, S.Instigators[0]);
				}
			}
			const int32 Blockers = FMath::RoundToInt(Cfg.Actors * Cfg.BlockChurn);
			for (int32 B = 0; B < Blockers; ++B)
			{
				UCapabilityComponent* Caps = S.Actors[(Frame * Blockers + B) % Cfg.Actors]->Caps;
				const FGameplayTag Churned = S.BlockTags[(Frame + B) % S.BlockTags.Num()];
				if (Caps->IsBlocked(Churned))
				{
					Caps->UnblockCapabilities(Churned, S.Instigators.Last());
				}
				else
				{
					Caps->BlockCapabilities(Churned, S.Instigators.Last());
				}
			}
		};

		for (int32 F = 0; F < 30; ++F) // warm-up: request activity reaches its steady state
		{
			Drive();
			S.W.Tick();
		}
		int64 ActivationsBefore = 0;
		for (const TArray<UCapStress*>& Own : S.Caps)
		{
			for (const UCapStress* Cap : Own)
			{
				ActivationsBefore += Cap->IsActive() ? 1 : 0;
			}
		}
		constexpr int32 Frames = 300;
		TArray<double> Samples;
		FSectionSum Sections;
		for (int32 F = 0; F < Frames; ++F)
		{
			Drive();
			const double T0 = FPlatformTime::Seconds();
			S.W.Tick();
			Samples.Add((FPlatformTime::Seconds() - T0) * 1000.0);
			Sections.Add(S.W.System());
		}
		int32 Active = 0;
		for (const TArray<UCapStress*>& Own : S.Caps)
		{
			for (const UCapStress* Cap : Own)
			{
				Active += Cap->IsActive() ? 1 : 0;
			}
		}
		Samples.Sort();
		double Sum = 0.0;
		for (const double Sample : Samples)
		{
			Sum += Sample;
		}
		const int32 Total = Cfg.Actors * Cfg.Caps;
		const double AvgMs = Sum / Frames;
		const FString Line = FString::Printf(
			TEXT("STRESS %s: actors=%d caps/actor=%d total=%d active=%d awake=%d | tick avg=%.3fms p50=%.3fms p95=%.3fms ns/cap=%.1f"),
			Cfg.Label, Cfg.Actors, Cfg.Caps, Total, Active, S.W.System()->CountAwake(), AvgMs, Samples[Frames / 2],
			Samples[Frames * 95 / 100], AvgMs * 1.0e6 / FMath::Max(1, Total));
		UE_LOG(LogCapabilitiesTests, Display, TEXT("%s"), *Line);
		UE_LOG(LogCapabilitiesTests, Display, TEXT("%s"), *Sections.Line(Cfg.Label));
		Test.AddInfo(Line);
		Test.TestTrue(FString::Printf(TEXT("%s: capabilities are active"), Cfg.Label), Active > 0 && ActivationsBefore > 0);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsStressTest, "Capabilities.Perf.Stress", CapTests::Flags)
bool FCapTestsStressTest::RunTest(const FString&)
{
	using namespace CapTests;
	FStressCase Requirements;
	Requirements.Label = TEXT("requirements idle-polled");
	Requirements.bRequestOnly = false;
	Requirements.bRequirements = true;
	RunStress(*this, Requirements);

	FStressCase Publish = Requirements;
	Publish.Label = TEXT("requirements + publish churn 10%");
	Publish.PublishChurn = 0.1f;
	RunStress(*this, Publish);

	FStressCase Blocks;
	Blocks.Label = TEXT("20 blockers, 7 instigators + block churn 10%");
	Blocks.bRequestOnly = false;
	Blocks.Blocks = 20;
	Blocks.BlockChurn = 0.1f;
	RunStress(*this, Blocks);

	FStressCase Claims;
	Claims.Label = TEXT("claims by active capabilities, request-only");
	Claims.bActiveClaims = true;
	Claims.bRequirements = true;
	Claims.RequestsPerActorPerSecond = 4.0f;
	RunStress(*this, Claims);

	FStressCase Burst;
	Burst.Label = TEXT("request burst every 30 frames");
	Burst.BurstEvery = 30;
	Burst.bRequirements = true;
	RunStress(*this, Burst);

	FStressCase Big = Claims;
	Big.Label = TEXT("5000x20 claims + requirements + churn");
	Big.Actors = 5000;
	Big.PublishChurn = 0.02f;
	Big.Blocks = 5;
	Big.BlockChurn = 0.02f;
	RunStress(*this, Big);
	return true;
}

#endif
