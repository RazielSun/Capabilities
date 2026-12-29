// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapDemoArena.h"

#include "CapDemoShapes.h"
#include "CapDemoStunPad.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"

namespace CapDemoArena
{
	const FLinearColor Floor(0.35f, 0.36f, 0.38f);
	const FLinearColor Wall(0.55f, 0.56f, 0.6f);
	const FLinearColor Block(0.45f, 0.4f, 0.32f);
}

ACapDemoArena::ACapDemoArena()
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

void ACapDemoArena::BeginPlay()
{
	Super::BeginPlay();
	BuildFloorAndWalls();
	BuildLabels();
	FActorSpawnParameters Params;
	Params.Owner = this;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	PlayerStart = GetWorld()->SpawnActor<APlayerStart>(GetStartLocation(), FRotator::ZeroRotator, Params);
	StunPad = GetWorld()->SpawnActor<ACapDemoStunPad>(GetPadLocation() + FVector(0.0f, 0.0f, 60.0f), FRotator::ZeroRotator, Params);
	if (bSpawnLighting && !TActorIterator<ADirectionalLight>(GetWorld()))
	{
		SpawnLighting();
	}
}

void ACapDemoArena::BuildFloorAndWalls()
{
	using namespace CapDemoShapes;
	USceneComponent* Root = GetRootComponent();
	AddShape(this, Root, ECapDemoShape::Cube, FVector(0.0f, 0.0f, -25.0f), FVector(3000.0f, 2000.0f, 50.0f), CapDemoArena::Floor, true);
	AddShape(this, Root, ECapDemoShape::Cube, FVector(1525.0f, 0.0f, 50.0f), FVector(50.0f, 2100.0f, 100.0f), CapDemoArena::Wall, true);
	AddShape(this, Root, ECapDemoShape::Cube, FVector(-1525.0f, 0.0f, 50.0f), FVector(50.0f, 2100.0f, 100.0f), CapDemoArena::Wall, true);
	AddShape(this, Root, ECapDemoShape::Cube, FVector(0.0f, 1025.0f, 50.0f), FVector(3000.0f, 50.0f, 100.0f), CapDemoArena::Wall, true);
	AddShape(this, Root, ECapDemoShape::Cube, FVector(0.0f, -1025.0f, 50.0f), FVector(3000.0f, 50.0f, 100.0f), CapDemoArena::Wall, true);
	// A block to jump on (an emote requested in the air is refused: it requires Grounded).
	AddShape(this, Root, ECapDemoShape::Cube, FVector(-200.0f, 650.0f, 30.0f), FVector(300.0f, 300.0f, 60.0f), CapDemoArena::Block, true);
}

void ACapDemoArena::AddLabel(const FString& Text, const FVector& Location, float Size)
{
	UTextRenderComponent* Label = NewObject<UTextRenderComponent>(this);
	Label->SetupAttachment(GetRootComponent());
	Label->SetRelativeLocation(Location);
	Label->SetRelativeRotation(FRotator(50.0f, 180.0f, 0.0f)); // faces the camera, which looks along +X from above
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetWorldSize(Size);
	Label->SetText(FText::FromString(Text));
	Label->RegisterComponent();
	AddInstanceComponent(Label);
}

void ACapDemoArena::BuildLabels()
{
	AddLabel(TEXT("STUN PAD"), GetPadLocation() + FVector(230.0f, 0.0f, 10.0f), 70.0f);
	AddLabel(TEXT("Capabilities demo"), FVector(-1300.0f, 0.0f, 10.0f), 90.0f);
	AddLabel(TEXT("jump block"), FVector(-400.0f, 650.0f, 70.0f), 50.0f);
}

void ACapDemoArena::SpawnLighting()
{
	AActor* Lights = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
	USceneComponent* Root = NewObject<USceneComponent>(Lights, TEXT("Root"));
	Lights->SetRootComponent(Root);
	Root->RegisterComponent();

	UDirectionalLightComponent* Sun = NewObject<UDirectionalLightComponent>(Lights, TEXT("Sun"));
	Sun->SetMobility(EComponentMobility::Movable);
	Sun->SetupAttachment(Root);
	Sun->SetRelativeRotation(FRotator(-45.0f, 30.0f, 0.0f));
	Sun->SetAtmosphereSunLight(true);
	Sun->SetIntensity(8.0f);
	Sun->RegisterComponent();

	USkyAtmosphereComponent* Sky = NewObject<USkyAtmosphereComponent>(Lights, TEXT("Sky"));
	Sky->SetupAttachment(Root);
	Sky->RegisterComponent();

	USkyLightComponent* Ambient = NewObject<USkyLightComponent>(Lights, TEXT("Ambient"));
	Ambient->SetMobility(EComponentMobility::Movable);
	Ambient->SetupAttachment(Root);
	Ambient->bRealTimeCapture = true;
	Ambient->RegisterComponent();
}
