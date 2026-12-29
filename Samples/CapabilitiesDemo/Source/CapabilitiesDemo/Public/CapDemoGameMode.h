// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// Run the demo on any empty map: /Engine/Maps/Entry?game=/Script/CapabilitiesDemo.CapDemoGameMode, or this game mode
// as a level's GameMode Override. It builds the arena, spawns the demo pawn on it and turns on showdebug capabilities.

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"

#include "CapDemoGameMode.generated.h"

class ACapDemoArena;

UCLASS()
class CAPABILITIESDEMO_API ACapDemoGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ACapDemoGameMode();

	/** Types `showdebug capabilities` for each new player, so the capability lines are on screen from the start. */
	UPROPERTY(EditAnywhere, Category = "Demo")
	bool bShowDebugOnStart = true;

	ACapDemoArena* GetArena() const { return Arena; }

protected:
	virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;
	virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;
	virtual void StartPlay() override;

private:
	/** The local player logs in before BeginPlay, so the arena is built the first time either needs it. */
	ACapDemoArena* EnsureArena();

	UPROPERTY(Transient)
	TObjectPtr<ACapDemoArena> Arena;
};

/** Uses Enhanced Input's player input whatever the project's input settings say. */
UCLASS()
class CAPABILITIESDEMO_API ACapDemoPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ACapDemoPlayerController();
};

/** Draws the controls at the bottom of the screen, also while showdebug is on (when AHUD skips DrawHUD). */
UCLASS()
class CAPABILITIESDEMO_API ACapDemoHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void PostRender() override;
};
