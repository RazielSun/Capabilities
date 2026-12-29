// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// The arena, built at BeginPlay from engine basic shapes around the world origin: a floor, low walls, a block to jump
// on, the stun pad, labels, a player start and (when the world has no directional light) a sun, sky and sky light.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "CapDemoArena.generated.h"

class ACapDemoStunPad;
class APlayerStart;

UCLASS()
class CAPABILITIESDEMO_API ACapDemoArena : public AActor
{
	GENERATED_BODY()

public:
	ACapDemoArena();

	/** Spawns the lights only where the world has no directional light of its own. */
	UPROPERTY(EditAnywhere, Category = "Demo")
	bool bSpawnLighting = true;

	APlayerStart* GetPlayerStart() const { return PlayerStart; }
	ACapDemoStunPad* GetStunPad() const { return StunPad; }
	/** Where the pawn starts, and where the pad is: the tour walks from one to the other. */
	static FVector GetStartLocation() { return FVector(-900.0f, 0.0f, 100.0f); }
	static FVector GetPadLocation() { return FVector(600.0f, 0.0f, 0.0f); }

protected:
	virtual void BeginPlay() override;

private:
	void BuildFloorAndWalls();
	void BuildLabels();
	void SpawnLighting();
	void AddLabel(const FString& Text, const FVector& Location, float Size);

	UPROPERTY(Transient)
	TObjectPtr<APlayerStart> PlayerStart;

	UPROPERTY(Transient)
	TObjectPtr<ACapDemoStunPad> StunPad;
};
