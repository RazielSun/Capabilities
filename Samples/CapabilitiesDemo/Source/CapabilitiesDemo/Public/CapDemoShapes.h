// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// The only content the demo uses: the engine's basic shapes and their material (/Engine/BasicShapes). Nothing from a
// template or a project, so the sample runs in any project on any engine version that ships them.

#include "CoreMinimal.h"

class AActor;
class UMaterialInstanceDynamic;
class UStaticMesh;
class UStaticMeshComponent;
class USceneComponent;

enum class ECapDemoShape : uint8
{
	Cube,
	Cylinder,
	Sphere,
	Cone,
};

namespace CapDemoShapes
{
	/** The vector parameter of /Engine/BasicShapes/BasicShapeMaterial that tints it. */
	CAPABILITIESDEMO_API extern const FName ColorParameter;

	CAPABILITIESDEMO_API UStaticMesh* LoadMesh(ECapDemoShape Shape);

	/** Gives the component the shape's mesh and a tinted instance of the basic shape material, which it returns. */
	CAPABILITIESDEMO_API UMaterialInstanceDynamic* Apply(UStaticMeshComponent* Component, ECapDemoShape Shape, const FLinearColor& Color);

	/**
	 * A runtime mesh component on Owner under Parent: shape, relative location, size in centimetres (the shapes are
	 * 100 cm), tint, and whether it blocks (BlockAll) or has no collision. Registered at once.
	 */
	CAPABILITIESDEMO_API UStaticMeshComponent* AddShape(AActor* Owner, USceneComponent* Parent, ECapDemoShape Shape,
		const FVector& Location, const FVector& SizeCm, const FLinearColor& Color, bool bCollides);
}
