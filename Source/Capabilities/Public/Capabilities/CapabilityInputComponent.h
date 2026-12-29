// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Capabilities/CapabilityInputBinding.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "InputActionValue.h"

#include "CapabilityInputComponent.generated.h"

class UBaseCapability;
class UCapabilityComponent;
class UEnhancedInputComponent;
class UInputAction;

/**
 * Host gate for bound input. InputTag is set for state edges (Started/Triggered), PulseClass for pulse bindings.
 * Return false to drop the edge or the request. Stopped edges are never filtered, so nothing stays held.
 */
DECLARE_DELEGATE_RetVal_TwoParams(bool, FCapabilityInputFilter, FGameplayTag /*InputTag*/, TSubclassOf<UBaseCapability> /*PulseClass*/);

/**
 * Character-owned semantic input snapshot consumed by capabilities.
 * Enhanced Input writes here; capabilities never own input binding lifetime.
 */
UCLASS(ClassGroup = (Capabilities))
class CAPABILITIES_API UCapabilityInputComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UCapabilityInputComponent();

	/**
	 * The actor's binder, called from its SetupPlayerInputComponent: resets the snapshot, then binds every complete row.
	 * Pulse rows call RequestCapability on the owner's capability component; state rows feed this snapshot (Started,
	 * Triggered, Completed and Canceled) and route Triggered/Stopped values through UCapabilityComponent::RouteInput.
	 * Incomplete rows warn and are skipped.
	 */
	void BindInput(UEnhancedInputComponent* EnhancedInput, TConstArrayView<FCapabilityInputBinding> Pulses,
		TConstArrayView<FCapabilityInputStateBinding> States);
	/** One state row bound in code (an action the actor also binds for its own use). */
	void BindInputState(UEnhancedInputComponent* EnhancedInput, const UInputAction* Action, FGameplayTag InputTag);
	void SetInputFilter(FCapabilityInputFilter InFilter) { Filter = MoveTemp(InFilter); }

	/** The bound handlers; also callable for synthetic edges (a context action that stands for a semantic one). */
	void HandleInputStarted(const FInputActionValue& Value, FGameplayTag InputTag);
	void HandleInputTriggered(const FInputActionValue& Value, FGameplayTag InputTag);
	void HandleInputStopped(const FInputActionValue& Value, FGameplayTag InputTag);

	void RecordStarted(FGameplayTag InputTag, const FInputActionValue& Value);
	void RecordTriggered(FGameplayTag InputTag, const FInputActionValue& Value);
	void RecordStopped(FGameplayTag InputTag, const FInputActionValue& Value);
	void ResetInput();

	bool WasActionStarted(FGameplayTag InputTag) const;
	bool WasActionStopped(FGameplayTag InputTag) const;
	bool IsActioning(FGameplayTag InputTag) const;
	FInputActionValue GetValue(FGameplayTag InputTag) const;
	float GetAxis1D(FGameplayTag InputTag) const;
	FVector2D GetAxis2D(FGameplayTag InputTag) const;
	FVector GetAxis3D(FGameplayTag InputTag) const;

	/** Consumes this frame's Started edge so later capabilities cannot claim the same action. */
	bool ConsumeAction(FGameplayTag InputTag, UObject* Instigator);

private:
	struct FInputState
	{
		FInputActionValue Value;
		uint64 StartedSerial = 0;
		uint64 StoppedSerial = 0;
		uint64 ConsumedSerial = 0;
		bool bActioning = false;
	};

	void HandlePulse(TSubclassOf<UBaseCapability> CapabilityClass);
	bool Allows(FGameplayTag InputTag, TSubclassOf<UBaseCapability> PulseClass) const;
	UCapabilityComponent* GetCapabilities() const;
	uint64 GetCurrentSerial() const;
	uint64 GetTargetSerial() const;
	FInputState* FindState(FGameplayTag InputTag);
	const FInputState* FindState(FGameplayTag InputTag) const;

	TMap<FGameplayTag, FInputState> InputStates;
	FCapabilityInputFilter Filter;
	mutable TWeakObjectPtr<UCapabilityComponent> CachedCapabilities;
};
