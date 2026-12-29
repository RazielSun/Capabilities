// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// The demo pawn's movement capabilities. None of them includes another: they meet only through tags.
//
//   Ground  publishes CapDemo.State.Grounded while the character walks (others require it)
//   Move    always on; turns the move axis into movement; a block from someone else stops it
//   Sprint  held input: active while the sprint input is held and the pawn is grounded
//   Jump    a one-shot on request; requires Grounded
//   Dash    on request; blocks CapDemo.Capability.Movement while active, which holds Move, Sprint and Jump down but
//           never the dash itself (its own claim), and a stun from outside still ends it (bDeactivateWhenBlocked)

#include "CoreMinimal.h"
#include "Capabilities/BaseCapability.h"

#include "CapDemoMovementCapabilities.generated.h"

class ACharacter;
class UCharacterMovementComponent;

/** Shared helpers of the demo's capabilities: the owner as a character, and one log line per start and stop. */
UCLASS(Abstract)
class CAPABILITIESDEMO_API UCapDemoCapability : public UBaseCapability
{
	GENERATED_BODY()

protected:
	ACharacter* GetCharacter() const;
	UCharacterMovementComponent* GetCharacterMovement() const;
	virtual void OnActivated() override;
	virtual void OnDeactivated() override;
};

/** Publishes CapDemo.State.Grounded while the character movement walks. A state publisher: always active. */
UCLASS()
class CAPABILITIESDEMO_API UCapDemoGroundCapability : public UCapDemoCapability
{
	GENERATED_BODY()

public:
	UCapDemoGroundCapability();

protected:
	virtual bool ShouldActivate() const override { return true; }
	virtual bool ShouldDeactivate() const override { return false; }
	virtual void OnActivated() override;
	virtual void TickActive(float DeltaTime) override;
	virtual void OnDeactivated() override;

private:
	void Publish(bool bGrounded);
	bool bPublished = false;
};

/** Always on: feeds the move axis (CapDemo.Input.Move) to the character in world space. Stops while blocked by others. */
UCLASS()
class CAPABILITIESDEMO_API UCapDemoMoveCapability : public UCapDemoCapability
{
	GENERATED_BODY()

public:
	UCapDemoMoveCapability();

protected:
	virtual bool ShouldActivate() const override { return true; }
	virtual bool ShouldDeactivate() const override { return false; }
	virtual void TickActive(float DeltaTime) override;
};

/** Held input: active while CapDemo.Input.Sprint is held; raises the walk speed and publishes CapDemo.State.Sprinting. */
UCLASS()
class CAPABILITIESDEMO_API UCapDemoSprintCapability : public UCapDemoCapability
{
	GENERATED_BODY()

public:
	UCapDemoSprintCapability();

	UPROPERTY(EditDefaultsOnly, Category = "Sprint")
	float SprintSpeed = 900.0f;

protected:
	virtual bool ShouldActivate() const override;
	virtual bool ShouldDeactivate() const override;
	virtual void OnActivated() override;
	virtual void OnDeactivated() override;

private:
	float SavedSpeed = 0.0f;
};

/** A one-shot on request: jumps and stops in the same frame. Requires CapDemo.State.Grounded. */
UCLASS()
class CAPABILITIESDEMO_API UCapDemoJumpCapability : public UCapDemoCapability
{
	GENERATED_BODY()

public:
	UCapDemoJumpCapability();

protected:
	virtual bool ShouldActivate() const override { return true; }
	virtual bool ShouldDeactivate() const override { return true; }
	virtual void OnActivated() override;
};

/**
 * On request: launches the character forward and blocks CapDemo.Capability.Movement for Duration. Tagged
 * CapDemo.Capability.Movement.Dash, so the block matches its own tag, yet own claims never block their owner. A block
 * claimed by anyone else (the stun) ends it through bDeactivateWhenBlocked.
 */
UCLASS()
class CAPABILITIESDEMO_API UCapDemoDashCapability : public UCapDemoCapability
{
	GENERATED_BODY()

public:
	UCapDemoDashCapability();

	UPROPERTY(EditDefaultsOnly, Category = "Dash")
	float Duration = 0.3f;

	UPROPERTY(EditDefaultsOnly, Category = "Dash")
	float LaunchSpeed = 1800.0f;

protected:
	virtual bool ShouldActivate() const override { return true; }
	virtual bool ShouldDeactivate() const override { return GetActiveDuration() >= Duration; }
	virtual void OnActivated() override;
	virtual void OnDeactivated() override;
};
