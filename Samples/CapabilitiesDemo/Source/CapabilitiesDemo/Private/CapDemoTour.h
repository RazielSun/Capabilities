// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// The actor behind `capdemo.Tour` (CapDemoTour.cpp): a list of timed steps, each of which may wait for a condition.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Templates/SubclassOf.h"

#include "CapDemoTour.generated.h"

class ACapDemoCharacter;
class UBaseCapability;

UCLASS(Transient, NotPlaceable)
class ACapDemoTour : public AActor
{
	GENERATED_BODY()

public:
	ACapDemoTour() { PrimaryActorTick.bCanEverTick = true; }

	void Start(ACapDemoCharacter* InPawn, bool bInQuit, bool bInShots);
	virtual void Tick(float DeltaSeconds) override;

private:
	struct FStep
	{
		const TCHAR* Name;
		float Delay;
		TFunction<bool()> Run; // true when the step is done; a step that waits returns false until then
		float Timeout = 0.0f;
	};

	void AddSteps();
	void AddStunSteps();
	void Check(bool bOk, const TCHAR* What);
	void Shot(const TCHAR* Name) const;
	void Move(const FVector2D& Axis) const;
	void Sprint(bool bHeld) const;
	bool Request(TSubclassOf<UBaseCapability> Class) const;
	bool IsActive(TSubclassOf<UBaseCapability> Class) const;
	bool Has(FGameplayTag Tag) const;
	FString RowOf(const TCHAR* ClassName) const;
	void Finish();

	TWeakObjectPtr<ACapDemoCharacter> Pawn;
	TArray<FStep> Steps;
	int32 Current = 0;
	float StepTime = 0.0f;
	int32 Passed = 0;
	int32 Failed = 0;
	bool bQuit = false;
	bool bShots = false;
};
