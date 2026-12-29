// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// A magenta pad on the floor. Whoever steps on it is stunned: the pad requests the actor's stun capability, which blocks
// CapDemo.Capability.Movement with a blocker claim. The pad knows the stun capability's class, not the movement ones.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "CapDemoStunPad.generated.h"

class UBoxComponent;
class UPrimitiveComponent;
struct FHitResult;

UCLASS()
class CAPABILITIESDEMO_API ACapDemoStunPad : public AActor
{
	GENERATED_BODY()

public:
	ACapDemoStunPad();

	/** Requests the stun on the actor's capability component; false when it has none or no stun capability. */
	bool Stun(AActor* Actor) const;

protected:
	virtual void BeginPlay() override;

	UPROPERTY(VisibleAnywhere, Category = "Demo")
	TObjectPtr<UBoxComponent> Trigger;

private:
	UFUNCTION()
	void OnTriggerOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
};
