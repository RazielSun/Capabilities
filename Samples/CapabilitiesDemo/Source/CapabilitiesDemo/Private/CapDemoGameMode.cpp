// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapDemoGameMode.h"

#include "CapDemoArena.h"
#include "CapDemoCharacter.h"
#include "CapDemoLog.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerStart.h"

ACapDemoGameMode::ACapDemoGameMode()
{
	DefaultPawnClass = ACapDemoCharacter::StaticClass();
	PlayerControllerClass = ACapDemoPlayerController::StaticClass();
	HUDClass = ACapDemoHUD::StaticClass();
}

ACapDemoArena* ACapDemoGameMode::EnsureArena()
{
	if (!Arena)
	{
		FActorSpawnParameters Params;
		Params.Owner = this;
		Arena = GetWorld()->SpawnActor<ACapDemoArena>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		// Spawned before the world begins play, BeginPlay would wait: the player start must exist now.
		if (Arena && !Arena->HasActorBegunPlay())
		{
			Arena->DispatchBeginPlay();
		}
		UE_LOG(LogCapDemo, Display, TEXT("Arena built: floor, walls, jump block, stun pad at %s"), *ACapDemoArena::GetPadLocation().ToString());
	}
	return Arena;
}

void ACapDemoGameMode::StartPlay()
{
	EnsureArena();
	Super::StartPlay();
}

AActor* ACapDemoGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
	ACapDemoArena* Built = EnsureArena();
	return Built && Built->GetPlayerStart() ? Built->GetPlayerStart() : Super::ChoosePlayerStart_Implementation(Player);
}

void ACapDemoGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
	Super::HandleStartingNewPlayer_Implementation(NewPlayer);
	if (bShowDebugOnStart && NewPlayer && NewPlayer->IsLocalController())
	{
		NewPlayer->ConsoleCommand(TEXT("showdebug capabilities"));
	}
}

ACapDemoPlayerController::ACapDemoPlayerController()
{
	OverridePlayerInputClass = UEnhancedPlayerInput::StaticClass();
}

void ACapDemoHUD::PostRender()
{
	Super::PostRender();
	if (!Canvas)
	{
		return;
	}
	static const TCHAR* Lines[] = {
		TEXT("Capabilities demo.  WASD / left stick: move    Shift (hold): sprint    Space: jump    Q: dash    E: emote"),
		TEXT("Walk onto the magenta pad: a 2 s stun blocks CapDemo.Capability.Movement (move, sprint, jump, dash); the emote refuses it."),
		TEXT("Console (`): showdebug capabilities (on at start; type it again to hide)    capabilities.Dump    capdemo.Tour"),
	};
	UFont* Font = GEngine->GetSmallFont();
	const float LineHeight = 18.0f;
	float Y = Canvas->ClipY - LineHeight * (UE_ARRAY_COUNT(Lines) + 1);
	for (const TCHAR* Line : Lines)
	{
		DrawText(Line, FLinearColor::White, 16.0f, Y, Font);
		Y += LineHeight;
	}
}
