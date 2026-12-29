// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// The demo pawn's non-movement capabilities.
//
//   Stun   push: requested by the stun pad; blocks CapDemo.Capability.Movement and publishes CapDemo.State.Stunned
//   Emote  pull: request-only, so it sleeps between requests; requires CapDemo.State.Grounded, refuses
//          CapDemo.State.Stunned, and a stun that lands mid-emote ends it (bDeactivateWhenRequirementsLost)

#include "CoreMinimal.h"
#include "CapDemoMovementCapabilities.h"

#include "CapDemoActionCapabilities.generated.h"

/** On request: for Duration, blocks every movement capability (a blocker claim) and publishes CapDemo.State.Stunned. */
UCLASS()
class CAPABILITIESDEMO_API UCapDemoStunCapability : public UCapDemoCapability
{
	GENERATED_BODY()

public:
	UCapDemoStunCapability();

	UPROPERTY(EditDefaultsOnly, Category = "Stun")
	float Duration = 2.0f;

protected:
	virtual bool ShouldActivate() const override { return true; }
	virtual bool ShouldDeactivate() const override { return GetActiveDuration() >= Duration; }
	virtual void OnActivated() override;
	virtual void OnDeactivated() override;
};

/** On request: spins the pawn's body for Duration. Sleeps while idle; its requirements decide whether a request starts it. */
UCLASS()
class CAPABILITIESDEMO_API UCapDemoEmoteCapability : public UCapDemoCapability
{
	GENERATED_BODY()

public:
	UCapDemoEmoteCapability();

	UPROPERTY(EditDefaultsOnly, Category = "Emote")
	float Duration = 1.5f;

	UPROPERTY(EditDefaultsOnly, Category = "Emote")
	float SpinDegreesPerSecond = 540.0f;

protected:
	virtual bool ShouldActivate() const override { return true; }
	virtual bool ShouldDeactivate() const override { return GetActiveDuration() >= Duration; }
	virtual void OnActivated() override;
	virtual void TickActive(float DeltaTime) override;
	virtual void OnDeactivated() override;
};
