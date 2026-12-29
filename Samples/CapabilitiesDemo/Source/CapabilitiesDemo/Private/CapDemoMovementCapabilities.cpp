// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapDemoMovementCapabilities.h"

#include "CapDemoLog.h"
#include "CapDemoTags.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityInputComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"

// UCapDemoCapability

ACharacter* UCapDemoCapability::GetCharacter() const
{
	return Cast<ACharacter>(GetOwnerActor());
}

UCharacterMovementComponent* UCapDemoCapability::GetCharacterMovement() const
{
	const ACharacter* Character = GetCharacter();
	return Character ? Character->GetCharacterMovement() : nullptr;
}

void UCapDemoCapability::OnActivated()
{
	UE_LOG(LogCapDemo, Display, TEXT("%s started"), *GetClass()->GetName());
}

void UCapDemoCapability::OnDeactivated()
{
	const FCapabilityDeactivationParams& Params = GetDeactivationParams();
	const TCHAR* Why = Params.bBlocked ? TEXT("blocked by someone else") : Params.bRequirementsLost ? TEXT("requirements lost") : TEXT("done");
	UE_LOG(LogCapDemo, Display, TEXT("%s stopped after %.2f s (%s)"), *GetClass()->GetName(), GetActiveDuration(), Why);
}

// UCapDemoGroundCapability

UCapDemoGroundCapability::UCapDemoGroundCapability()
{
	TickGroup = ECapabilityTickGroup::Input;
	DebugCategory = TEXT("State");
	CapabilityTags.AddTag(CapDemoTags::Sense_Ground);
}

void UCapDemoGroundCapability::OnActivated()
{
	Super::OnActivated();
	TickActive(0.0f);
}

void UCapDemoGroundCapability::TickActive(float DeltaTime)
{
	const UCharacterMovementComponent* Movement = GetCharacterMovement();
	Publish(Movement && Movement->IsMovingOnGround());
}

void UCapDemoGroundCapability::OnDeactivated()
{
	Publish(false);
	Super::OnDeactivated();
}

void UCapDemoGroundCapability::Publish(bool bGrounded)
{
	if (bGrounded == bPublished)
	{
		return;
	}
	bPublished = bGrounded;
	if (bGrounded)
	{
		GetCapabilityComponent()->AddActiveTag(CapDemoTags::State_Grounded, this);
	}
	else
	{
		GetCapabilityComponent()->RemoveActiveTag(CapDemoTags::State_Grounded, this);
	}
}

// UCapDemoMoveCapability

UCapDemoMoveCapability::UCapDemoMoveCapability()
{
	TickGroup = ECapabilityTickGroup::Movement;
	DebugCategory = TEXT("Movement");
	CapabilityTags.AddTag(CapDemoTags::Movement_Walk);
	bDeactivateWhenBlocked = true;
}

void UCapDemoMoveCapability::TickActive(float DeltaTime)
{
	// Axis X is right (world +Y), axis Y is forward (world +X): the camera looks along +X.
	const FVector2D Axis = GetCapabilityInput() ? GetCapabilityInput()->GetAxis2D(CapDemoTags::Input_Move) : FVector2D::ZeroVector;
	if (ACharacter* Character = GetCharacter(); Character && !Axis.IsNearlyZero())
	{
		Character->AddMovementInput(FVector(Axis.Y, Axis.X, 0.0f).GetClampedToMaxSize(1.0f));
	}
}

// UCapDemoSprintCapability

UCapDemoSprintCapability::UCapDemoSprintCapability()
{
	TickGroup = ECapabilityTickGroup::Movement;
	TickGroupOrder = -1; // before Move, so the speed is set when Move adds input
	DebugCategory = TEXT("Movement");
	CapabilityTags.AddTag(CapDemoTags::Movement_Sprint);
	ActivationRequiredTags.AddTag(CapDemoTags::State_Grounded);
	bDeactivateWhenBlocked = true;
}

bool UCapDemoSprintCapability::ShouldActivate() const
{
	return GetCapabilityInput() && GetCapabilityInput()->IsActioning(CapDemoTags::Input_Sprint);
}

bool UCapDemoSprintCapability::ShouldDeactivate() const
{
	return !ShouldActivate();
}

void UCapDemoSprintCapability::OnActivated()
{
	Super::OnActivated();
	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		SavedSpeed = Movement->MaxWalkSpeed;
		Movement->MaxWalkSpeed = SprintSpeed;
	}
	GetCapabilityComponent()->AddActiveTag(CapDemoTags::State_Sprinting, this);
}

void UCapDemoSprintCapability::OnDeactivated()
{
	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		Movement->MaxWalkSpeed = SavedSpeed;
	}
	GetCapabilityComponent()->RemoveActiveTag(CapDemoTags::State_Sprinting, this);
	Super::OnDeactivated();
}

// UCapDemoJumpCapability

UCapDemoJumpCapability::UCapDemoJumpCapability()
{
	TickGroup = ECapabilityTickGroup::Movement;
	DebugCategory = TEXT("Movement");
	CapabilityTags.AddTag(CapDemoTags::Movement_Jump);
	ActivationRequiredTags.AddTag(CapDemoTags::State_Grounded);
	bActivatesOnRequestOnly = true;
}

void UCapDemoJumpCapability::OnActivated()
{
	Super::OnActivated();
	if (ACharacter* Character = GetCharacter())
	{
		Character->Jump(); // the character clears the press after its next movement update
	}
}

// UCapDemoDashCapability

UCapDemoDashCapability::UCapDemoDashCapability()
{
	TickGroup = ECapabilityTickGroup::ActionMovement;
	DebugCategory = TEXT("Movement");
	CapabilityTags.AddTag(CapDemoTags::Movement_Dash);
	bActivatesOnRequestOnly = true;
	bDeactivateWhenBlocked = true;
}

void UCapDemoDashCapability::OnActivated()
{
	Super::OnActivated();
	// Blocks every CapDemo.Capability.Movement.* capability, its own tag included: own claims never block their owner.
	GetCapabilityComponent()->BlockCapabilities(CapDemoTags::Movement, this);
	GetCapabilityComponent()->AddActiveTag(CapDemoTags::State_Dashing, this);
	if (ACharacter* Character = GetCharacter())
	{
		Character->LaunchCharacter(Character->GetActorForwardVector() * LaunchSpeed, true, false);
	}
}

void UCapDemoDashCapability::OnDeactivated()
{
	GetCapabilityComponent()->UnblockCapabilities(CapDemoTags::Movement, this);
	GetCapabilityComponent()->RemoveActiveTag(CapDemoTags::State_Dashing, this);
	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		Movement->Velocity = Movement->Velocity.GetClampedToMaxSize(Movement->MaxWalkSpeed);
	}
	Super::OnDeactivated();
}
