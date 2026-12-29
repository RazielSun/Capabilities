// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU

#include "GameplayDebuggerCategory.h"

class AActor;
class APlayerController;

/**
 * The `Capabilities` Gameplay Debugger category: CapabilityDebug::MakeTextLines for the selected actor (or, with none
 * selected, the local player's pawn), coloured by line kind. Registered by the CapabilitiesDebugger module, off by
 * default like the engine's own optional categories: toggle it with its slot key in the debugger.
 */
class CAPABILITIESDEBUGGER_API FGameplayDebuggerCategory_Capabilities : public FGameplayDebuggerCategory
{
public:
	/** The name the category is registered under. */
	static const FName CategoryName;

	FGameplayDebuggerCategory_Capabilities();
	static TSharedRef<FGameplayDebuggerCategory> MakeInstance();

	virtual void CollectData(APlayerController* OwnerPC, AActor* DebugActor) override;
};

#endif
