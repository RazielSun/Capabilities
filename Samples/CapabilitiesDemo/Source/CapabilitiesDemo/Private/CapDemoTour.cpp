// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// `capdemo.Tour [quit] [shots]`: plays the demo by itself through the same seams the keys use (the input snapshot and
// RequestCapability), and checks what each step should show. One `CapDemo tour: PASS|FAIL <what>` line per check, then a
// summary. `quit` ends the game after the summary; `shots` takes a screenshot (with the HUD) at three moments.

#include "CapDemoTour.h"

#include "CapDemoActionCapabilities.h"
#include "CapDemoArena.h"
#include "CapDemoCharacter.h"
#include "CapDemoLog.h"
#include "CapDemoMovementCapabilities.h"
#include "CapDemoTags.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityDebug.h"
#include "Capabilities/CapabilityInputComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputActionValue.h"
#include "TimerManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

bool ACapDemoTour::Request(TSubclassOf<UBaseCapability> Class) const
{
	return Pawn->GetCapabilities()->RequestCapability(Class);
}

bool ACapDemoTour::IsActive(TSubclassOf<UBaseCapability> Class) const
{
	return Pawn->GetCapabilities()->IsCapabilityActive(Class);
}

bool ACapDemoTour::Has(FGameplayTag Tag) const
{
	return Pawn->GetCapabilities()->HasActiveTag(Tag);
}

void ACapDemoTour::Start(ACapDemoCharacter* InPawn, bool bInQuit, bool bInShots)
{
	Pawn = InPawn;
	bQuit = bInQuit;
	bShots = bInShots;
	AddSteps();
	AddStunSteps();
	UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour: %d steps"), Steps.Num());
}

void ACapDemoTour::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Pawn.IsValid())
	{
		UE_LOG(LogCapDemo, Error, TEXT("CapDemo tour: the pawn is gone"));
		Failed++;
		Finish();
		return;
	}
	StepTime += DeltaSeconds;
	while (Current < Steps.Num() && StepTime >= Steps[Current].Delay)
	{
		FStep& Step = Steps[Current];
		const bool bTimedOut = Step.Timeout > 0.0f && StepTime >= Step.Delay + Step.Timeout;
		if (!Step.Run() && !bTimedOut)
		{
			return;
		}
		if (bTimedOut)
		{
			Check(false, Step.Name);
		}
		UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour> %s"), Step.Name);
		Current++;
		StepTime = 0.0f;
	}
	if (Current >= Steps.Num())
	{
		Finish();
	}
}

void ACapDemoTour::Check(bool bOk, const TCHAR* What)
{
	(bOk ? Passed : Failed)++;
	UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour: %s %s"), bOk ? TEXT("PASS") : TEXT("FAIL"), What);
}

void ACapDemoTour::Shot(const TCHAR* Name) const
{
	if (bShots)
	{
		FScreenshotRequest::RequestScreenshot(FPaths::ScreenShotDir() / FString::Printf(TEXT("CapDemo_%s.png"), Name), true, false);
		UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour: screenshot CapDemo_%s.png requested"), Name);
	}
}

void ACapDemoTour::Move(const FVector2D& Axis) const
{
	UCapabilityInputComponent* Input = Pawn->GetCapabilityInput();
	if (Axis.IsNearlyZero())
	{
		Input->HandleInputStopped(FInputActionValue(Axis), CapDemoTags::Input_Move);
	}
	else
	{
		Input->HandleInputTriggered(FInputActionValue(Axis), CapDemoTags::Input_Move);
	}
}

void ACapDemoTour::Sprint(bool bHeld) const
{
	UCapabilityInputComponent* Input = Pawn->GetCapabilityInput();
	if (bHeld)
	{
		Input->HandleInputStarted(FInputActionValue(true), CapDemoTags::Input_Sprint);
		Input->HandleInputTriggered(FInputActionValue(true), CapDemoTags::Input_Sprint);
	}
	else
	{
		Input->HandleInputStopped(FInputActionValue(false), CapDemoTags::Input_Sprint);
	}
}

FString ACapDemoTour::RowOf(const TCHAR* ClassName) const
{
	for (const FCapabilityDebugTextLine& Line : CapabilityDebug::MakeTextLines(CapabilityDebug::CollectActor(Pawn.Get())))
	{
		if (Line.Text.Contains(FString::Printf(TEXT(" %s "), ClassName)))
		{
			return Line.Text.TrimStartAndEnd();
		}
	}
	return FString();
}

void ACapDemoTour::AddSteps()
{
	Steps.Add({TEXT("start: every request-driven capability sleeps"), 1.0f, [this] {
		CapabilityDebug::Dump(GetWorld());
		Check(Has(CapDemoTags::State_Grounded), TEXT("Ground publishes CapDemo.State.Grounded"));
		Check(RowOf(TEXT("CapDemoEmoteCapability")).StartsWith(TEXT("sleeping")), TEXT("Emote sleeps until requested"));
		return true; }});
	Steps.Add({TEXT("hold sprint and move right"), 0.5f, [this] { Sprint(true); Move(FVector2D(1.0f, 0.0f)); return true; }});
	Steps.Add({TEXT("sprinting"), 0.5f, [this] {
		Check(IsActive(UCapDemoSprintCapability::StaticClass()) && Has(CapDemoTags::State_Sprinting), TEXT("Sprint is active while held"));
		Check(Pawn->GetCharacterMovement()->MaxWalkSpeed > 800.0f, TEXT("Sprint raised the walk speed"));
		return true; }});
	Steps.Add({TEXT("dash while sprinting"), 0.5f, [this] { Request(UCapDemoDashCapability::StaticClass()); return true; }});
	Steps.Add({TEXT("dashing"), 0.1f, [this] {
		Check(IsActive(UCapDemoDashCapability::StaticClass()), TEXT("Dash runs although it blocks its own tag's parent"));
		Check(!IsActive(UCapDemoSprintCapability::StaticClass()), TEXT("the dash's block ended Sprint"));
		UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour: Sprint row: %s"), *RowOf(TEXT("CapDemoSprintCapability")));
		Shot(TEXT("dash"));
		return true; }});
	Steps.Add({TEXT("dash over, sprint again"), 0.5f, [this] {
		Check(!IsActive(UCapDemoDashCapability::StaticClass()), TEXT("Dash ended after its duration"));
		Check(IsActive(UCapDemoSprintCapability::StaticClass()), TEXT("Sprint resumed: still held, nothing blocks it"));
		Sprint(false);
		Move(FVector2D::ZeroVector);
		return true; }});
	Steps.Add({TEXT("emote"), 0.6f, [this] { Request(UCapDemoEmoteCapability::StaticClass()); return true; }});
	Steps.Add({TEXT("emoting"), 0.2f, [this] {
		Check(IsActive(UCapDemoEmoteCapability::StaticClass()), TEXT("Emote woke on request"));
		Shot(TEXT("emote"));
		return true; }});
	Steps.Add({TEXT("emote over"), 1.6f, [this] {
		Check(RowOf(TEXT("CapDemoEmoteCapability")).StartsWith(TEXT("sleeping")), TEXT("Emote sleeps again"));
		return Request(UCapDemoJumpCapability::StaticClass()); }});
	Steps.Add({TEXT("emote in the air"), 0.25f, [this] {
		Check(!Has(CapDemoTags::State_Grounded), TEXT("airborne after the jump"));
		Request(UCapDemoEmoteCapability::StaticClass());
		return true; }});
	Steps.Add({TEXT("emote refused in the air"), 0.1f, [this] {
		Check(!IsActive(UCapDemoEmoteCapability::StaticClass()), TEXT("Emote refused: requires CapDemo.State.Grounded"));
		UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour: Emote row: %s"), *RowOf(TEXT("CapDemoEmoteCapability")));
		return true; }});
}

void ACapDemoTour::AddStunSteps()
{
	Steps.Add({TEXT("walk onto the stun pad"), 1.5f, [this] {
		const FVector To = ACapDemoArena::GetPadLocation() - Pawn->GetActorLocation();
		Move(FVector2D(To.Y, To.X).GetSafeNormal());
		return Has(CapDemoTags::State_Stunned); }, 10.0f});
	Steps.Add({TEXT("stunned: dash and emote"), 0.2f, [this] {
		Move(FVector2D::ZeroVector);
		Check(!IsActive(UCapDemoMoveCapability::StaticClass()), TEXT("the stun's blocker stopped Move"));
		Request(UCapDemoDashCapability::StaticClass());
		Request(UCapDemoEmoteCapability::StaticClass());
		return true; }});
	Steps.Add({TEXT("both refused"), 0.1f, [this] {
		Check(!IsActive(UCapDemoDashCapability::StaticClass()), TEXT("Dash refused: blocked by the stun"));
		Check(!IsActive(UCapDemoEmoteCapability::StaticClass()), TEXT("Emote refused: CapDemo.State.Stunned is present"));
		UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour: Dash row: %s"), *RowOf(TEXT("CapDemoDashCapability")));
		UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour: Move row: %s"), *RowOf(TEXT("CapDemoMoveCapability")));
		CapabilityDebug::Dump(GetWorld());
		Shot(TEXT("stunned"));
		return true; }});
	Steps.Add({TEXT("wait for the stun to end"), 0.0f, [this] { return !Has(CapDemoTags::State_Stunned); }, 5.0f});
	Steps.Add({TEXT("dash after the stun"), 0.3f, [this] { Request(UCapDemoDashCapability::StaticClass()); return true; }});
	Steps.Add({TEXT("dash runs"), 0.1f, [this] {
		Check(IsActive(UCapDemoDashCapability::StaticClass()), TEXT("Dash runs once the stun is over"));
		Check(IsActive(UCapDemoMoveCapability::StaticClass()) == false, TEXT("Move is held down by the dash's own block"));
		return true; }});
	Steps.Add({TEXT("end"), 1.0f, [this] { CapabilityDebug::Dump(GetWorld()); return true; }});
}

void ACapDemoTour::Finish()
{
	SetActorTickEnabled(false);
	UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour: done, %d passed, %d failed"), Passed, Failed);
	if (bQuit)
	{
		RequestEngineExit(TEXT("capdemo.Tour quit"));
	}
	Destroy();
}

namespace CapDemoTour
{
	void Run(const TArray<FString>& Args, UWorld* World)
	{
		APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
		ACapDemoCharacter* Pawn = Player ? Cast<ACapDemoCharacter>(Player->GetPawn()) : nullptr;
		if (!Pawn)
		{
			// Typed before the pawn exists (an -ExecCmds argument runs before the first frame): try again shortly.
			FTimerHandle Retry;
			if (World)
			{
				World->GetTimerManager().SetTimer(Retry, [Args, World] { Run(Args, World); }, 0.5f, false);
			}
			UE_LOG(LogCapDemo, Display, TEXT("CapDemo tour: no demo pawn yet, retrying"));
			return;
		}
		ACapDemoTour* Tour = World->SpawnActor<ACapDemoTour>();
		Tour->Start(Pawn, Args.Contains(TEXT("quit")), Args.Contains(TEXT("shots")));
	}

	FAutoConsoleCommandWithWorldAndArgs Command(TEXT("capdemo.Tour"),
		TEXT("Plays the Capabilities demo by itself and checks each step. Arguments: quit (end the game after it), shots (screenshots)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Run));
}
