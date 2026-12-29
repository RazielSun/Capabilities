// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityInputComponent.h"

#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilitySystem.h"
#include "Capabilities/CapabilityTypes.h"
#include "EnhancedInputComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

UCapabilityInputComponent::UCapabilityInputComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UCapabilityInputComponent::BindInput(UEnhancedInputComponent* EnhancedInput, TConstArrayView<FCapabilityInputBinding> Pulses,
	TConstArrayView<FCapabilityInputStateBinding> States)
{
	if (!EnhancedInput)
	{
		if (!Pulses.IsEmpty() || !States.IsEmpty())
		{
			UE_LOG(LogCapabilities, Error, TEXT("'%s' needs Enhanced Input for capability bindings."), *GetNameSafe(GetOwner()));
		}
		return;
	}
	for (const FCapabilityInputBinding& Binding : Pulses)
	{
		if (!Binding.Action || !Binding.CapabilityClass)
		{
			UE_LOG(LogCapabilities, Warning, TEXT("'%s' has an incomplete capability input binding."), *GetNameSafe(GetOwner()));
			continue;
		}
		EnhancedInput->BindAction(Binding.Action, Binding.TriggerEvent, this, &UCapabilityInputComponent::HandlePulse, Binding.CapabilityClass);
	}
	ResetInput();
	for (const FCapabilityInputStateBinding& Binding : States)
	{
		if (!Binding.Action || !Binding.InputTag.IsValid())
		{
			UE_LOG(LogCapabilities, Warning, TEXT("'%s' has an incomplete capability input-state binding."), *GetNameSafe(GetOwner()));
			continue;
		}
		BindInputState(EnhancedInput, Binding.Action, Binding.InputTag);
	}
}

void UCapabilityInputComponent::BindInputState(UEnhancedInputComponent* EnhancedInput, const UInputAction* Action, FGameplayTag InputTag)
{
	check(EnhancedInput && Action && InputTag.IsValid());
	EnhancedInput->BindAction(Action, ETriggerEvent::Started, this, &UCapabilityInputComponent::HandleInputStarted, InputTag);
	EnhancedInput->BindAction(Action, ETriggerEvent::Triggered, this, &UCapabilityInputComponent::HandleInputTriggered, InputTag);
	EnhancedInput->BindAction(Action, ETriggerEvent::Completed, this, &UCapabilityInputComponent::HandleInputStopped, InputTag);
	EnhancedInput->BindAction(Action, ETriggerEvent::Canceled, this, &UCapabilityInputComponent::HandleInputStopped, InputTag);
}

void UCapabilityInputComponent::HandleInputStarted(const FInputActionValue& Value, FGameplayTag InputTag)
{
	if (Allows(InputTag, nullptr))
	{
		RecordStarted(InputTag, Value);
	}
}

void UCapabilityInputComponent::HandleInputTriggered(const FInputActionValue& Value, FGameplayTag InputTag)
{
	if (!Allows(InputTag, nullptr))
	{
		return;
	}
	RecordTriggered(InputTag, Value);
	if (UCapabilityComponent* Capabilities = GetCapabilities())
	{
		Capabilities->RouteInput(InputTag, Value);
	}
}

void UCapabilityInputComponent::HandleInputStopped(const FInputActionValue& Value, FGameplayTag InputTag)
{
	RecordStopped(InputTag, Value);
	if (UCapabilityComponent* Capabilities = GetCapabilities())
	{
		Capabilities->RouteInput(InputTag, Value);
	}
}

void UCapabilityInputComponent::HandlePulse(TSubclassOf<UBaseCapability> CapabilityClass)
{
	if (!Allows(FGameplayTag(), CapabilityClass))
	{
		return;
	}
	if (UCapabilityComponent* Capabilities = GetCapabilities())
	{
		Capabilities->RequestCapability(CapabilityClass);
	}
}

bool UCapabilityInputComponent::Allows(FGameplayTag InputTag, TSubclassOf<UBaseCapability> PulseClass) const
{
	return !Filter.IsBound() || Filter.Execute(InputTag, PulseClass);
}

UCapabilityComponent* UCapabilityInputComponent::GetCapabilities() const
{
	if (!CachedCapabilities.IsValid() && GetOwner())
	{
		CachedCapabilities = GetOwner()->FindComponentByClass<UCapabilityComponent>();
	}
	return CachedCapabilities.Get();
}

void UCapabilityInputComponent::RecordStarted(FGameplayTag InputTag, const FInputActionValue& Value)
{
	check(IsInGameThread());
	if (!InputTag.IsValid())
	{
		return;
	}
	FInputState& State = InputStates.FindOrAdd(InputTag);
	State.Value = Value;
	State.StartedSerial = GetTargetSerial();
	State.bActioning = true;
	if (UCapabilityComponent* Capabilities = GetCapabilities())
	{
		// 0.6.6: sleepers that declared this input (WakeInputTags) decide in the frame the edge is stamped for.
		Capabilities->WakeOnInputEdge(InputTag, State.StartedSerial);
	}
}

void UCapabilityInputComponent::RecordTriggered(FGameplayTag InputTag, const FInputActionValue& Value)
{
	check(IsInGameThread());
	if (!InputTag.IsValid())
	{
		return;
	}
	FInputState& State = InputStates.FindOrAdd(InputTag);
	State.Value = Value;
	State.bActioning = true;
}

void UCapabilityInputComponent::RecordStopped(FGameplayTag InputTag, const FInputActionValue& Value)
{
	check(IsInGameThread());
	if (!InputTag.IsValid())
	{
		return;
	}
	FInputState& State = InputStates.FindOrAdd(InputTag);
	State.Value = Value;
	State.StoppedSerial = GetTargetSerial();
	State.bActioning = false;
}

void UCapabilityInputComponent::ResetInput()
{
	check(IsInGameThread());
	InputStates.Empty();
}

bool UCapabilityInputComponent::WasActionStarted(FGameplayTag InputTag) const
{
	const FInputState* State = FindState(InputTag);
	const uint64 Serial = GetCurrentSerial();
	return State && Serial != 0 && State->StartedSerial == Serial && State->ConsumedSerial != Serial;
}

bool UCapabilityInputComponent::WasActionStopped(FGameplayTag InputTag) const
{
	const FInputState* State = FindState(InputTag);
	const uint64 Serial = GetCurrentSerial();
	return State && Serial != 0 && State->StoppedSerial == Serial;
}

bool UCapabilityInputComponent::IsActioning(FGameplayTag InputTag) const
{
	const FInputState* State = FindState(InputTag);
	return State && State->bActioning;
}

FInputActionValue UCapabilityInputComponent::GetValue(FGameplayTag InputTag) const
{
	if (const FInputState* State = FindState(InputTag))
	{
		return State->Value;
	}
	return FInputActionValue();
}

float UCapabilityInputComponent::GetAxis1D(FGameplayTag InputTag) const
{
	const FInputActionValue Value = GetValue(InputTag);
	return Value.GetValueType() == EInputActionValueType::Axis1D ? Value.Get<float>() : 0.0f;
}

FVector2D UCapabilityInputComponent::GetAxis2D(FGameplayTag InputTag) const
{
	const FInputActionValue Value = GetValue(InputTag);
	return Value.GetValueType() == EInputActionValueType::Axis2D ? Value.Get<FVector2D>() : FVector2D::ZeroVector;
}

FVector UCapabilityInputComponent::GetAxis3D(FGameplayTag InputTag) const
{
	const FInputActionValue Value = GetValue(InputTag);
	return Value.GetValueType() == EInputActionValueType::Axis3D ? Value.Get<FVector>() : FVector::ZeroVector;
}

bool UCapabilityInputComponent::ConsumeAction(FGameplayTag InputTag, UObject* Instigator)
{
	check(IsInGameThread());
	if (!Instigator)
	{
		return false;
	}
	FInputState* State = FindState(InputTag);
	const uint64 Serial = GetCurrentSerial();
	if (!State || Serial == 0 || State->StartedSerial != Serial || State->ConsumedSerial == Serial)
	{
		return false;
	}
	State->ConsumedSerial = Serial;
	return true;
}

uint64 UCapabilityInputComponent::GetCurrentSerial() const
{
	if (const UWorld* World = GetWorld())
	{
		if (const UCapabilitySystem* System = World->GetSubsystem<UCapabilitySystem>())
		{
			return System->GetFrameSerial();
		}
	}
	return 0;
}

uint64 UCapabilityInputComponent::GetTargetSerial() const
{
	if (const UWorld* World = GetWorld())
	{
		if (const UCapabilitySystem* System = World->GetSubsystem<UCapabilitySystem>())
		{
			return System->GetRequestTargetSerial();
		}
	}
	return 0;
}

UCapabilityInputComponent::FInputState* UCapabilityInputComponent::FindState(FGameplayTag InputTag)
{
	return InputTag.IsValid() ? InputStates.Find(InputTag) : nullptr;
}

const UCapabilityInputComponent::FInputState* UCapabilityInputComponent::FindState(FGameplayTag InputTag) const
{
	return InputTag.IsValid() ? InputStates.Find(InputTag) : nullptr;
}
