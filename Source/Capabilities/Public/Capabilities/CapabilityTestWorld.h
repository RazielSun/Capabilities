// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// Test fixture for hosts and the plugin's own specs: a throwaway Game world whose capability schedule is ticked through
// UCapabilitySystem::TickCapabilities with fixed deltas, no map, no GameMode and no engine tick. Header-only; include
// it from automation tests (it is compiled only where WITH_DEV_AUTOMATION_TESTS is set).

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Capabilities/CapabilitySystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"

/**
 * Owns one Game world for the duration of a test:
 *
 *   FCapabilityTestWorld W;
 *   AMyCharacter* Actor = W.SpawnDeferred<AMyCharacter>();   // add or tune capabilities before BeginPlay here
 *   FCapabilityTestWorld::FinishSpawning(Actor);            // BeginPlay: capabilities register
 *   W.Tick(10);                                             // ten capability frames of 1/60 s
 *
 * Spawned actors are destroyed with the world. Not copyable.
 */
struct FCapabilityTestWorld
{
	static constexpr float DefaultDelta = 1.0f / 60.0f;

	UWorld* World = nullptr;
	TArray<AActor*> Spawned;

	explicit FCapabilityTestWorld(FName WorldName = FName(TEXT("CapabilityTestWorld")))
	{
		World = UWorld::CreateWorld(EWorldType::Game, false, WorldName);
		FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
		Context.SetCurrentWorld(World);
		FURL URL;
		World->InitializeActorsForPlay(URL);
		World->BeginPlay();
		World->GetWorldSettings()->NotifyBeginPlay(); // no GameMode or GameInstance: begin play directly
		check(World->HasBegunPlay());
	}

	~FCapabilityTestWorld()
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

	FCapabilityTestWorld(const FCapabilityTestWorld&) = delete;
	FCapabilityTestWorld& operator=(const FCapabilityTestWorld&) = delete;

	UCapabilitySystem* System() const { return World->GetSubsystem<UCapabilitySystem>(); }

	/** Runs capability frames with a fixed delta (the engine's world tick never runs). */
	void Tick(int32 Frames = 1, float DeltaSeconds = DefaultDelta) const
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			System()->TickCapabilities(DeltaSeconds);
		}
	}

	/** Spawns without BeginPlay, so capabilities can be added and configured first; then call FinishSpawning. */
	template <typename T = AActor>
	T* SpawnDeferred(UClass* ActorClass = T::StaticClass())
	{
		FActorSpawnParameters Params;
		Params.bDeferConstruction = true;
		T* Actor = World->SpawnActor<T>(ActorClass, FTransform::Identity, Params);
		Spawned.Add(Actor);
		return Actor;
	}

	static void FinishSpawning(AActor* Actor) { Actor->FinishSpawning(FTransform::Identity); }

	/** Spawns and begins play at once. */
	template <typename T = AActor>
	T* Spawn(UClass* ActorClass = T::StaticClass())
	{
		T* Actor = SpawnDeferred<T>(ActorClass);
		FinishSpawning(Actor);
		return Actor;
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
};

#endif
