// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapDemoStunPad.h"

#include "CapDemoActionCapabilities.h"
#include "CapDemoLog.h"
#include "CapDemoShapes.h"
#include "Capabilities/CapabilityComponent.h"
#include "Components/BoxComponent.h"

ACapDemoStunPad::ACapDemoStunPad()
{
	Trigger = CreateDefaultSubobject<UBoxComponent>(TEXT("Trigger"));
	Trigger->InitBoxExtent(FVector(150.0f, 150.0f, 60.0f));
	Trigger->SetCollisionProfileName(TEXT("Trigger"));
	SetRootComponent(Trigger);
}

void ACapDemoStunPad::BeginPlay()
{
	Super::BeginPlay();
	CapDemoShapes::AddShape(this, Trigger, ECapDemoShape::Cylinder, FVector(0.0f, 0.0f, -58.0f), FVector(300.0f, 300.0f, 4.0f),
		FLinearColor(0.75f, 0.1f, 0.65f), false);
	Trigger->OnComponentBeginOverlap.AddDynamic(this, &ACapDemoStunPad::OnTriggerOverlap);
}

bool ACapDemoStunPad::Stun(AActor* Actor) const
{
	UCapabilityComponent* Capabilities = Actor ? Actor->FindComponentByClass<UCapabilityComponent>() : nullptr;
	if (!Capabilities || !Capabilities->FindCapability<UCapDemoStunCapability>())
	{
		return false;
	}
	UE_LOG(LogCapDemo, Display, TEXT("Stun pad: %s stepped on it, stun requested"), *Actor->GetName());
	return Capabilities->RequestCapability<UCapDemoStunCapability>();
}

void ACapDemoStunPad::OnTriggerOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	Stun(OtherActor);
}
