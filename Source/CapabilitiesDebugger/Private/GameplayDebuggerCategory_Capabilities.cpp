// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "GameplayDebuggerCategory_Capabilities.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU

#include "Capabilities/CapabilityDebug.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

const FName FGameplayDebuggerCategory_Capabilities::CategoryName(TEXT("Capabilities"));

FGameplayDebuggerCategory_Capabilities::FGameplayDebuggerCategory_Capabilities()
{
	// Without a selection the category shows the player's own pawn.
	bShowOnlyWithDebugActor = false;
}

TSharedRef<FGameplayDebuggerCategory> FGameplayDebuggerCategory_Capabilities::MakeInstance()
{
	return MakeShared<FGameplayDebuggerCategory_Capabilities>();
}

void FGameplayDebuggerCategory_Capabilities::CollectData(APlayerController* OwnerPC, AActor* DebugActor)
{
	const AActor* Picked = DebugActor ? DebugActor : (OwnerPC ? OwnerPC->GetPawn() : nullptr);
	const AActor* Target = CapabilityDebug::FindDebugTarget(Picked);
	if (!Target)
	{
		AddTextLine(FString::Printf(TEXT("{grey}%s has no capability component"), *GetNameSafe(Picked)));
		return;
	}
	for (const FCapabilityDebugTextLine& Line : CapabilityDebug::MakeTextLines(CapabilityDebug::CollectActor(Target)))
	{
		AddTextLine(FString::Printf(TEXT("{%s}%s"), CapabilityDebug::GetLineColorName(Line.Kind), *Line.Text));
	}
}

#endif
