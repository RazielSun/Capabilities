// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
// Generic capabilities attached at runtime to every Character when -CapProbe is on the command line.

#pragma once

#include "CoreMinimal.h"
#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityComponent.h"
#include "Subsystems/WorldSubsystem.h"

#include "CapProbe.generated.h"

class ACharacter;

namespace CapProbe
{
	/** `-CapProbe`: attach probe capabilities to every Character (server/standalone) and drive them with a bot. */
	bool IsEnabled();
	/** `-CapProbeStress=<hz>`: crumb events per second per bot-driven pawn (traffic measurements). 0 = off. */
	float GetStressRate();
}

USTRUCT()
struct FCapProbeSprintParams
{
	GENERATED_BODY()

	UPROPERTY()
	float Speed = 0.0f;
};

USTRUCT()
struct FCapProbeCounter
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Count = 0;
};

/** Per-process counters printed by the probe subsystem (single-player and network checks read them from the log). */
struct FCapProbeStats
{
	int32 Sprints = 0;
	int32 Emotes = 0;
	int32 Jumps = 0;
	int32 Waves = 0;
	int32 Replayed = 0;
	int32 Rejected = 0;
	int32 Cosmetic = 0;
	int32 Pulses = 0;
	static FCapProbeStats& Get();
};

/** Control-only bot: walks in a circle, holds sprint 2 s of every 5 s, requests an emote every 3 s and a jump every 2.5 s. */
UCLASS(HideDropdown)
class UCapProbeBotCapability : public UBaseCapability
{
	GENERATED_BODY()

public:
	UCapProbeBotCapability();
	bool IsSprintHeld() const { return bSprintHeld && IsActive(); }

protected:
	virtual bool ShouldActivate() const override;
	virtual bool ShouldDeactivate() const override;
	virtual void TickActive(float DeltaTime) override;
	virtual void OnDeactivated() override;

private:
	float Clock = 0.0f;
	float Heading = 0.0f;
	bool bSprintHeld = false;
};

/** Crumb: the control side decides; the speed travels as an activation param and is applied on every side. */
UCLASS(HideDropdown)
class UCapProbeSprintCapability : public UBaseCapability
{
	GENERATED_BODY()

public:
	UCapProbeSprintCapability();

protected:
	virtual bool ShouldActivate() const override;
	virtual bool ShouldDeactivate() const override;
	virtual void PreActivation(FCapabilityActivationParams& Params) const override;
	virtual void OnActivated() override;
	virtual void OnDeactivated() override;

private:
	float BaseSpeed = 0.0f;
};

/** Crumb, request-activated: blocks movement capabilities while active and raises "Wave" events. */
UCLASS(HideDropdown)
class UCapProbeEmoteCapability : public UBaseCapability
{
	GENERATED_BODY()

public:
	UCapProbeEmoteCapability();

protected:
	virtual bool ShouldActivate() const override;
	virtual bool ShouldDeactivate() const override;
	virtual void OnActivated() override;
	virtual void TickActive(float DeltaTime) override;
	virtual void OnDeactivated() override;
	virtual void OnCrumbEvent(FName EventName, const FInstancedStruct& Payload) override;

private:
	float WaveClock = 0.0f;
	int32 Waves = 0;
};

/** Crumb, request-activated: the control side jumps (movement replication carries the motion). */
UCLASS(HideDropdown)
class UCapProbeJumpCapability : public UBaseCapability
{
	GENERATED_BODY()

public:
	UCapProbeJumpCapability();

protected:
	virtual bool ShouldActivate() const override;
	virtual bool ShouldDeactivate() const override;
	virtual void OnActivated() override;
	virtual void OnDeactivated() override;
};

/** Local: every machine decides on its own from replicated velocity (cosmetic). */
UCLASS(HideDropdown)
class UCapProbeCosmeticCapability : public UBaseCapability
{
	GENERATED_BODY()

public:
	UCapProbeCosmeticCapability();

protected:
	virtual bool ShouldActivate() const override;
	virtual bool ShouldDeactivate() const override;
	virtual void OnActivated() override;
};

/** Crumb, -CapProbeStress: active while the bot drives the pawn; raises "Pulse" events at the stress rate. */
UCLASS(HideDropdown)
class UCapProbeStressCapability : public UBaseCapability
{
	GENERATED_BODY()

public:
	UCapProbeStressCapability();

protected:
	virtual bool ShouldActivate() const override;
	virtual bool ShouldDeactivate() const override;
	virtual void OnActivated() override;
	virtual void TickActive(float DeltaTime) override;
	virtual void OnCrumbEvent(FName EventName, const FInstancedStruct& Payload) override;

private:
	float Budget = 0.0f;
	int32 Count = 0;
};

/** The composition is fixed by the class, so the replicated copy created on clients has the same capabilities. */
UCLASS(HideDropdown)
class UCapProbeCapabilityComponent : public UCapabilityComponent
{
	GENERATED_BODY()

public:
	UCapProbeCapabilityComponent();
};

UCLASS()
class UCapProbeSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

private:
	void Attach(AActor* Actor);
	void Pulse();

	FDelegateHandle SpawnHandle;
	FTimerHandle PulseTimer;
	bool bStun = false;
	int32 Attached = 0;
	int32 Pulses = 0;
};
