// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "InputTriggers.h"
#include "Templates/SubclassOf.h"

#include "CapabilityInputBinding.generated.h"

class UBaseCapability;
class UInputAction;

/** Declarative pulse input: an Enhanced Input event requests an already-composed capability. */
USTRUCT(BlueprintType)
struct CAPABILITIES_API FCapabilityInputBinding
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, Category = "Capability Input")
	TObjectPtr<UInputAction> Action;

	UPROPERTY(EditDefaultsOnly, Category = "Capability Input")
	ETriggerEvent TriggerEvent = ETriggerEvent::Started;

	UPROPERTY(EditDefaultsOnly, Category = "Capability Input")
	TSubclassOf<UBaseCapability> CapabilityClass;
};

/** Declarative Enhanced Input source for the character-owned capability input snapshot. */
USTRUCT(BlueprintType)
struct CAPABILITIES_API FCapabilityInputStateBinding
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, Category = "Capability Input")
	TObjectPtr<UInputAction> Action;

	UPROPERTY(EditDefaultsOnly, Category = "Capability Input", meta = (Categories = "Input"))
	FGameplayTag InputTag;
};
