// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// Shared fixture of the plugin's automation tests: a throwaway Game world ticked through
// UCapabilitySystem::TickCapabilities, the test-only tags and spawn helpers.

#include "CapabilitiesTestTypes.h"

#include "Capabilities/CapabilitySystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayTagsManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace CapTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	constexpr float Dt = 1.0f / 60.0f;

	/**
	 * The specs' tags live with the specs (Source/CapabilitiesTests/Tags), not in Config/Tags: registered the first time a
	 * spec asks for one, so hosts, their pickers and packaged builds never carry them.
	 */
	inline void EnsureTestTags()
	{
		static bool bRegistered = false;
		if (!bRegistered)
		{
			bRegistered = true;
			if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Capabilities")))
			{
				UGameplayTagsManager::Get().AddTagIniSearchPath(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Source"), TEXT("CapabilitiesTests"), TEXT("Tags")));
			}
		}
	}

	inline FGameplayTag Tag(const TCHAR* Name)
	{
		EnsureTestTags();
		return FGameplayTag::RequestGameplayTag(FName(Name));
	}

	struct FTestWorld
	{
		UWorld* World = nullptr;
		TArray<AActor*> Spawned;

		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("CapTestsWorld")));
			FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::Game);
			Ctx.SetCurrentWorld(World);
			FURL URL;
			World->InitializeActorsForPlay(URL);
			World->BeginPlay();
			World->GetWorldSettings()->NotifyBeginPlay(); // no GameMode/GameInstance: begin play directly
			check(World->HasBegunPlay());
		}
		~FTestWorld()
		{
			if (!World)
			{
				return;
			}
			for (AActor* Actor : Spawned)
			{
				if (IsValid(Actor))
				{
					Actor->Destroy();
				}
			}
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
		/**
		 * Tears the world down the way a world destroyed without EndPlay goes: subsystems deinitialize while the actors
		 * still hold their registrations. The actors are left to GC; the fixture owns nothing afterwards.
		 */
		void DestroyWithoutEndPlay()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
			World = nullptr;
			Spawned.Reset();
		}
		UCapabilitySystem* System() const { return World->GetSubsystem<UCapabilitySystem>(); }
		void Tick(int32 Frames = 1) const
		{
			for (int32 I = 0; I < Frames; ++I)
			{
				System()->TickCapabilities(Dt);
			}
		}
		/** Spawns deferred so capabilities can be added and configured before BeginPlay. */
		ACapTestActor* Begin(UClass* ActorClass = ACapTestActor::StaticClass())
		{
			FActorSpawnParameters Params;
			Params.bDeferConstruction = true;
			ACapTestActor* Actor = World->SpawnActor<ACapTestActor>(ActorClass, FTransform::Identity, Params);
			Spawned.Add(Actor);
			return Actor;
		}
		static void Finish(ACapTestActor* Actor) { Actor->FinishSpawning(FTransform::Identity); }
	};

	template <typename T>
	T* Add(ACapTestActor* Actor) { return Cast<T>(Actor->Caps->AddCapability(T::StaticClass())); }
}

#endif
