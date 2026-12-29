// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapDemoActionCapabilities.h"

#include "CapDemoCharacter.h"
#include "CapDemoTags.h"
#include "Capabilities/CapabilityComponent.h"
#include "Components/StaticMeshComponent.h"

// UCapDemoStunCapability

UCapDemoStunCapability::UCapDemoStunCapability()
{
	TickGroup = ECapabilityTickGroup::Gameplay;
	DebugCategory = TEXT("Status");
	CapabilityTags.AddTag(CapDemoTags::Status_Stun);
	bActivatesOnRequestOnly = true;
}

void UCapDemoStunCapability::OnActivated()
{
	Super::OnActivated();
	// Push: the stun knows what it stops. Walk, sprint, jump and dash are all CapDemo.Capability.Movement.*.
	GetCapabilityComponent()->BlockCapabilities(CapDemoTags::Movement, this);
	GetCapabilityComponent()->AddActiveTag(CapDemoTags::State_Stunned, this);
}

void UCapDemoStunCapability::OnDeactivated()
{
	GetCapabilityComponent()->UnblockCapabilities(CapDemoTags::Movement, this);
	GetCapabilityComponent()->RemoveActiveTag(CapDemoTags::State_Stunned, this);
	Super::OnDeactivated();
}

// UCapDemoEmoteCapability

UCapDemoEmoteCapability::UCapDemoEmoteCapability()
{
	TickGroup = ECapabilityTickGroup::Gameplay;
	DebugCategory = TEXT("Action");
	CapabilityTags.AddTag(CapDemoTags::Action_Emote);
	bActivatesOnRequestOnly = true;
	// Pull: the emote knows what it needs. Not a movement capability, so the stun's blocker does not name it.
	ActivationRequiredTags.AddTag(CapDemoTags::State_Grounded);
	ActivationBlockedTags.AddTag(CapDemoTags::State_Stunned);
	bDeactivateWhenRequirementsLost = true;
}

void UCapDemoEmoteCapability::OnActivated()
{
	Super::OnActivated();
	GetCapabilityComponent()->AddActiveTag(CapDemoTags::State_Emoting, this);
}

void UCapDemoEmoteCapability::TickActive(float DeltaTime)
{
	if (const ACapDemoCharacter* Character = Cast<ACapDemoCharacter>(GetOwnerActor()))
	{
		Character->GetBody()->AddLocalRotation(FRotator(0.0f, SpinDegreesPerSecond * DeltaTime, 0.0f));
	}
}

void UCapDemoEmoteCapability::OnDeactivated()
{
	if (const ACapDemoCharacter* Character = Cast<ACapDemoCharacter>(GetOwnerActor()))
	{
		Character->GetBody()->SetRelativeRotation(FRotator::ZeroRotator);
	}
	GetCapabilityComponent()->RemoveActiveTag(CapDemoTags::State_Emoting, this);
	Super::OnDeactivated();
}
