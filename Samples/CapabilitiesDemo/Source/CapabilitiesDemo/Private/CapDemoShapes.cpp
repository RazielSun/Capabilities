// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapDemoShapes.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

const FName CapDemoShapes::ColorParameter(TEXT("Color"));

UStaticMesh* CapDemoShapes::LoadMesh(ECapDemoShape Shape)
{
	const TCHAR* Path = TEXT("/Engine/BasicShapes/Cube.Cube");
	switch (Shape)
	{
	case ECapDemoShape::Cylinder: Path = TEXT("/Engine/BasicShapes/Cylinder.Cylinder"); break;
	case ECapDemoShape::Sphere: Path = TEXT("/Engine/BasicShapes/Sphere.Sphere"); break;
	case ECapDemoShape::Cone: Path = TEXT("/Engine/BasicShapes/Cone.Cone"); break;
	default: break;
	}
	return LoadObject<UStaticMesh>(nullptr, Path);
}

UMaterialInstanceDynamic* CapDemoShapes::Apply(UStaticMeshComponent* Component, ECapDemoShape Shape, const FLinearColor& Color)
{
	Component->SetStaticMesh(LoadMesh(Shape));
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!Base)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Base, Component);
	Material->SetVectorParameterValue(ColorParameter, Color);
	Component->SetMaterial(0, Material);
	return Material;
}

UStaticMeshComponent* CapDemoShapes::AddShape(AActor* Owner, USceneComponent* Parent, ECapDemoShape Shape,
	const FVector& Location, const FVector& SizeCm, const FLinearColor& Color, bool bCollides)
{
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Owner);
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetupAttachment(Parent);
	Component->SetRelativeLocation(Location);
	Component->SetRelativeScale3D(SizeCm / 100.0f);
	Component->SetCollisionProfileName(bCollides ? TEXT("BlockAll") : TEXT("NoCollision"));
	Apply(Component, Shape, Color);
	Component->RegisterComponent();
	Owner->AddInstanceComponent(Component);
	return Component;
}
