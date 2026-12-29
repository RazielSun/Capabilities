// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// Shared fixture of the plugin's automation tests: the public FCapabilityTestWorld, the test-only tags and spawn helpers.

#include "CapabilitiesTestTypes.h"

#include "Capabilities/CapabilitySystem.h"
#include "Capabilities/CapabilityTestWorld.h"
#include "GameplayTagsManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU
// Here, not in the debugger specs: in a unity file these must come before any `using namespace CapTests`, whose
// Flags their parameters would shadow (-Wshadow).
#include "GameplayDebuggerAddonManager.h"
#include "GameplayDebuggerCategory_Capabilities.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

DEFINE_LOG_CATEGORY_STATIC(LogCapabilitiesTests, Log, All);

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

	/** The public fixture (Capabilities/CapabilityTestWorld.h) plus spawn helpers typed for the specs' test actor. */
	struct FTestWorld : FCapabilityTestWorld
	{
		FTestWorld() : FCapabilityTestWorld(FName(TEXT("CapTestsWorld"))) {}
		/** Spawns deferred so capabilities can be added and configured before BeginPlay. */
		ACapTestActor* Begin(UClass* ActorClass = ACapTestActor::StaticClass()) { return SpawnDeferred<ACapTestActor>(ActorClass); }
		static void Finish(ACapTestActor* Actor) { FinishSpawning(Actor); }
	};

	template <typename T>
	T* Add(ACapTestActor* Actor) { return Cast<T>(Actor->Caps->AddCapability(T::StaticClass())); }
}

#endif
