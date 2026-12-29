// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapProbe.h"

#include "Capabilities/CapabilitySystem.h"
#include "Capabilities/CapabilityTestHooks.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "NativeGameplayTags.h"
#include "TimerManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, CapabilitiesProbe)

DEFINE_LOG_CATEGORY_STATIC(LogCapProbe, Log, All);

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_CapProbe_Move, "CapProbe.Move");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_CapProbe_Move_Sprint, "CapProbe.Move.Sprint");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_CapProbe_Move_Jump, "CapProbe.Move.Jump");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_CapProbe_Action_Emote, "CapProbe.Action.Emote");

namespace CapProbe
{
	bool IsEnabled()
	{
		static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("CapProbe"));
		return bEnabled;
	}

	float GetStressRate()
	{
		static const float Rate = [] {
			float Value = 0.0f;
			FParse::Value(FCommandLine::Get(), TEXT("CapProbeStress="), Value);
			return FMath::Clamp(Value, 0.0f, 120.0f);
		}();
		return Rate;
	}

	ACharacter* GetCharacter(const UBaseCapability* Capability)
	{
		return Cast<ACharacter>(Capability->GetOwnerActor());
	}

	UCapProbeBotCapability* GetBot(const UBaseCapability* Capability)
	{
		const UCapabilityComponent* Component = Capability->GetCapabilityComponent();
		return Component ? Component->FindCapability<UCapProbeBotCapability>() : nullptr;
	}
}

FCapProbeStats& FCapProbeStats::Get()
{
	static FCapProbeStats Stats;
	return Stats;
}

// ------------------------------------------------------------------------------------------------ Bot

UCapProbeBotCapability::UCapProbeBotCapability()
{
	NetMode = ECapabilityNetMode::ControlOnly;
	TickGroup = ECapabilityTickGroup::Input;
	DebugCategory = TEXT("Probe");
}

bool UCapProbeBotCapability::ShouldActivate() const
{
	const APawn* Pawn = Cast<APawn>(GetOwnerActor());
	return Pawn && Pawn->IsLocallyControlled();
}

bool UCapProbeBotCapability::ShouldDeactivate() const
{
	return !ShouldActivate();
}

void UCapProbeBotCapability::OnDeactivated()
{
	bSprintHeld = false;
}

void UCapProbeBotCapability::TickActive(float DeltaTime)
{
	APawn* Pawn = Cast<APawn>(GetOwnerActor());
	UCapabilityComponent* Component = GetCapabilityComponent();
	if (!Pawn || !Component)
	{
		return;
	}
	Heading += DeltaTime * 40.0f;
	Pawn->AddMovementInput(FRotator(0.0f, Heading, 0.0f).Vector(), 1.0f);

	const float Previous = Clock;
	Clock += DeltaTime;
	auto Crossed = [&](float Period, float Offset) {
		return FMath::FloorToInt((Previous - Offset) / Period) != FMath::FloorToInt((Clock - Offset) / Period);
	};
	if (Crossed(5.0f, 0.0f)) { bSprintHeld = true; }
	if (Crossed(5.0f, 2.0f)) { bSprintHeld = false; }
	if (Crossed(3.0f, 2.5f)) { Component->RequestCapability<UCapProbeEmoteCapability>(); }
	if (Crossed(2.5f, 1.0f)) { Component->RequestCapability<UCapProbeJumpCapability>(); }
}

// ------------------------------------------------------------------------------------------------ Sprint

UCapProbeSprintCapability::UCapProbeSprintCapability()
{
	NetMode = ECapabilityNetMode::Crumb;
	TickGroup = ECapabilityTickGroup::Movement;
	CapabilityTags.AddTag(TAG_CapProbe_Move_Sprint);
	DebugCategory = TEXT("Probe");
	bDeactivateWhenBlocked = true;
}

bool UCapProbeSprintCapability::ShouldActivate() const
{
	const UCapProbeBotCapability* Bot = CapProbe::GetBot(this);
	return Bot && Bot->IsSprintHeld();
}

bool UCapProbeSprintCapability::ShouldDeactivate() const
{
	return !ShouldActivate();
}

void UCapProbeSprintCapability::PreActivation(FCapabilityActivationParams& Params) const
{
	const ACharacter* Character = CapProbe::GetCharacter(this);
	const float Base = Character && Character->GetCharacterMovement() ? Character->GetCharacterMovement()->MaxWalkSpeed : 600.0f;
	Params.Payload = FInstancedStruct::Make(FCapProbeSprintParams{Base * 1.5f});
}

void UCapProbeSprintCapability::OnActivated()
{
	++FCapProbeStats::Get().Sprints;
	FCapProbeStats::Get().Replayed += GetActivationParams().bReplayed ? 1 : 0;
	ACharacter* Character = CapProbe::GetCharacter(this);
	const FCapProbeSprintParams* Params = GetActivationParams().Payload.GetPtr<FCapProbeSprintParams>();
	if (Character && Character->GetCharacterMovement() && Params)
	{
		BaseSpeed = Character->GetCharacterMovement()->MaxWalkSpeed;
		Character->GetCharacterMovement()->MaxWalkSpeed = Params->Speed;
	}
}

void UCapProbeSprintCapability::OnDeactivated()
{
	FCapProbeStats::Get().Rejected += GetDeactivationParams().bRejected ? 1 : 0;
	ACharacter* Character = CapProbe::GetCharacter(this);
	if (Character && Character->GetCharacterMovement() && BaseSpeed > 0.0f)
	{
		Character->GetCharacterMovement()->MaxWalkSpeed = BaseSpeed;
	}
}

// ------------------------------------------------------------------------------------------------ Emote

UCapProbeEmoteCapability::UCapProbeEmoteCapability()
{
	NetMode = ECapabilityNetMode::Crumb;
	TickGroup = ECapabilityTickGroup::Gameplay;
	CapabilityTags.AddTag(TAG_CapProbe_Action_Emote);
	DebugCategory = TEXT("Probe");
	bActivatesOnRequestOnly = true;
}

bool UCapProbeEmoteCapability::ShouldActivate() const
{
	return WasActivationRequestedThisFrame();
}

bool UCapProbeEmoteCapability::ShouldDeactivate() const
{
	return GetActiveDuration() >= 0.6f;
}

void UCapProbeEmoteCapability::OnActivated()
{
	++FCapProbeStats::Get().Emotes;
	WaveClock = 0.0f;
	// Reproduced on every side by the replayed activation (no network block needed).
	GetCapabilityComponent()->BlockCapabilities(TAG_CapProbe_Move, this);
}

void UCapProbeEmoteCapability::TickActive(float DeltaTime)
{
	if (!HasControl())
	{
		return;
	}
	WaveClock += DeltaTime;
	if (WaveClock >= 0.15f)
	{
		WaveClock = 0.0f;
		CrumbEvent(TEXT("Wave"), FInstancedStruct::Make(FCapProbeCounter{++Waves}));
	}
}

void UCapProbeEmoteCapability::OnDeactivated()
{
	if (UCapabilityComponent* Component = GetCapabilityComponent())
	{
		Component->UnblockCapabilities(TAG_CapProbe_Move, this);
	}
}

void UCapProbeEmoteCapability::OnCrumbEvent(FName EventName, const FInstancedStruct& Payload)
{
	++FCapProbeStats::Get().Waves;
}

// ------------------------------------------------------------------------------------------------ Jump

UCapProbeJumpCapability::UCapProbeJumpCapability()
{
	NetMode = ECapabilityNetMode::Crumb;
	TickGroup = ECapabilityTickGroup::ActionMovement;
	CapabilityTags.AddTag(TAG_CapProbe_Move_Jump);
	DebugCategory = TEXT("Probe");
	bActivatesOnRequestOnly = true;
}

bool UCapProbeJumpCapability::ShouldActivate() const
{
	return WasActivationRequestedThisFrame();
}

bool UCapProbeJumpCapability::ShouldDeactivate() const
{
	return GetActiveDuration() >= 0.25f;
}

void UCapProbeJumpCapability::OnActivated()
{
	++FCapProbeStats::Get().Jumps;
	if (ACharacter* Character = CapProbe::GetCharacter(this); Character && HasControl())
	{
		Character->Jump();
	}
}

void UCapProbeJumpCapability::OnDeactivated()
{
	if (ACharacter* Character = CapProbe::GetCharacter(this); Character && HasControl())
	{
		Character->StopJumping();
	}
}

// ------------------------------------------------------------------------------------------------ Cosmetic

UCapProbeCosmeticCapability::UCapProbeCosmeticCapability()
{
	NetMode = ECapabilityNetMode::Local;
	TickGroup = ECapabilityTickGroup::AfterGameplay;
	DebugCategory = TEXT("Probe");
}

bool UCapProbeCosmeticCapability::ShouldActivate() const
{
	return GetOwnerActor() && GetOwnerActor()->GetVelocity().SizeSquared2D() > FMath::Square(50.0f);
}

bool UCapProbeCosmeticCapability::ShouldDeactivate() const
{
	return !ShouldActivate();
}

void UCapProbeCosmeticCapability::OnActivated()
{
	++FCapProbeStats::Get().Cosmetic;
}

// ------------------------------------------------------------------------------------------------ Stress

UCapProbeStressCapability::UCapProbeStressCapability()
{
	NetMode = ECapabilityNetMode::Crumb;
	TickGroup = ECapabilityTickGroup::Gameplay;
	DebugCategory = TEXT("Probe");
}

bool UCapProbeStressCapability::ShouldActivate() const
{
	const UCapProbeBotCapability* Bot = CapProbe::GetBot(this);
	return CapProbe::GetStressRate() > 0.0f && Bot && Bot->IsActive();
}

bool UCapProbeStressCapability::ShouldDeactivate() const
{
	return !ShouldActivate();
}

void UCapProbeStressCapability::OnActivated()
{
	Budget = 0.0f;
}

void UCapProbeStressCapability::TickActive(float DeltaTime)
{
	if (!HasControl() || CapabilityTestHooks::IsQuiescing())
	{
		return;
	}
	Budget = FMath::Min(Budget + DeltaTime * CapProbe::GetStressRate(), 4.0f);
	while (Budget >= 1.0f)
	{
		Budget -= 1.0f;
		CrumbEvent(TEXT("Pulse"), FInstancedStruct::Make(FCapProbeCounter{++Count}));
	}
}

void UCapProbeStressCapability::OnCrumbEvent(FName EventName, const FInstancedStruct& Payload)
{
	++FCapProbeStats::Get().Pulses;
}

// ------------------------------------------------------------------------------------------------ Component + subsystem

UCapProbeCapabilityComponent::UCapProbeCapabilityComponent()
{
	AddDefaultCapability<UCapProbeBotCapability>();
	AddDefaultCapability<UCapProbeSprintCapability>();
	AddDefaultCapability<UCapProbeEmoteCapability>();
	AddDefaultCapability<UCapProbeJumpCapability>();
	AddDefaultCapability<UCapProbeCosmeticCapability>();
	AddDefaultCapability<UCapProbeStressCapability>();
}

bool UCapProbeSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld() && CapProbe::IsEnabled();
}

void UCapProbeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (InWorld.GetNetMode() != NM_Client)
	{
		// The server (or standalone game) owns the composition; clients receive the replicated component.
		SpawnHandle = InWorld.AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &UCapProbeSubsystem::Attach));
		for (TActorIterator<ACharacter> It(&InWorld); It; ++It)
		{
			Attach(*It);
		}
	}
	InWorld.GetTimerManager().SetTimer(PulseTimer, FTimerDelegate::CreateUObject(this, &UCapProbeSubsystem::Pulse), 1.0f, true);
	UE_LOG(LogCapProbe, Display, TEXT("CapProbe active in %s (net mode %d)"), *InWorld.GetMapName(), static_cast<int32>(InWorld.GetNetMode()));
}

void UCapProbeSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		World->RemoveOnActorSpawnedHandler(SpawnHandle);
		World->GetTimerManager().ClearTimer(PulseTimer);
	}
	Super::Deinitialize();
}

void UCapProbeSubsystem::Attach(AActor* Actor)
{
	ACharacter* Character = Cast<ACharacter>(Actor);
	if (!Character || Character->FindComponentByClass<UCapabilityComponent>())
	{
		return;
	}
	UCapProbeCapabilityComponent* Component = NewObject<UCapProbeCapabilityComponent>(Character, TEXT("CapProbeCapabilities"));
	Component->SetIsReplicated(true);
	Character->AddInstanceComponent(Component);
	Component->RegisterComponent(); // BeginPlay follows when the character already began play
	++Attached;
}

void UCapProbeSubsystem::Pulse()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	++Pulses;
	// Server stun: 1.5 s of every 7 s, through network blocks (the control side applies and replays them).
	if (World->GetNetMode() != NM_Client && !CapabilityTestHooks::IsQuiescing())
	{
		const bool bWantStun = (Pulses % 7) < 2;
		if (bWantStun != bStun)
		{
			bStun = bWantStun;
			for (TActorIterator<ACharacter> It(World); It; ++It)
			{
				if (UCapabilityComponent* Component = It->FindComponentByClass<UCapabilityComponent>())
				{
					if (bStun)
					{
						Component->NetBlockCapabilities(TAG_CapProbe_Move_Sprint, TEXT("ProbeStun"));
					}
					else
					{
						Component->NetUnblockCapabilities(TAG_CapProbe_Move_Sprint, TEXT("ProbeStun"));
					}
				}
			}
		}
	}
	if (Pulses % 5 == 0)
	{
		int32 Components = 0;
		int32 Networked = 0;
		int32 Controlled = 0;
		for (TActorIterator<ACharacter> It(World); It; ++It)
		{
			if (const UCapabilityComponent* Component = It->FindComponentByClass<UCapabilityComponent>())
			{
				++Components;
				Networked += Component->IsNetworked() ? 1 : 0;
				Controlled += Component->HasControl() ? 1 : 0;
			}
		}
		const FCapProbeStats& Stats = FCapProbeStats::Get();
		const UCapabilitySystem* System = World->GetSubsystem<UCapabilitySystem>();
		UE_LOG(LogCapProbe, Display, TEXT("CapProbe stats: netmode=%d attached=%d comps=%d networked=%d control=%d sprints=%d (replayed %d, rejected %d) emotes=%d jumps=%d waves=%d cosmetic=%d pulses=%d sched_avg_ms=%.4f"),
			static_cast<int32>(World->GetNetMode()), Attached, Components, Networked, Controlled, Stats.Sprints, Stats.Replayed, Stats.Rejected, Stats.Emotes,
			Stats.Jumps, Stats.Waves, Stats.Cosmetic, Stats.Pulses, System ? System->GetStats().AvgFrameMs : 0.0);
	}
}
