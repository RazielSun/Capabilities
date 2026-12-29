// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// The demo pawn: a character composed of the demo's capabilities. It owns input (made in code: no input assets) and
// draws its published state as a body colour; it never decides anything a capability decides.

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GameplayTagContainer.h"

#include "CapDemoCharacter.generated.h"

class UCameraComponent;
class UCapabilityComponent;
class UCapabilityInputComponent;
class UInputAction;
class UInputMappingContext;
class UMaterialInstanceDynamic;
class USpringArmComponent;
class UStaticMeshComponent;

UCLASS()
class CAPABILITIESDEMO_API ACapDemoCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	ACapDemoCharacter(const FObjectInitializer& ObjectInitializer);

	UCapabilityComponent* GetCapabilities() const { return Capabilities; }
	UCapabilityInputComponent* GetCapabilityInput() const { return CapabilityInput; }
	UStaticMeshComponent* GetBody() const { return Body; }
	/** The body colour for the published state: stunned, dashing, emoting, sprinting, else idle. */
	FLinearColor GetStateColor() const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	UPROPERTY(VisibleAnywhere, Category = "Capabilities")
	TObjectPtr<UCapabilityComponent> Capabilities;

	UPROPERTY(VisibleAnywhere, Category = "Capabilities")
	TObjectPtr<UCapabilityInputComponent> CapabilityInput;

	UPROPERTY(VisibleAnywhere, Category = "Demo")
	TObjectPtr<USpringArmComponent> CameraBoom;

	UPROPERTY(VisibleAnywhere, Category = "Demo")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere, Category = "Demo")
	TObjectPtr<UStaticMeshComponent> Body;

	UPROPERTY(VisibleAnywhere, Category = "Demo")
	TObjectPtr<UStaticMeshComponent> Nose;

private:
	void CreateInput();
	UInputAction* MakeAction(const TCHAR* Name, bool bAxis2D);
	void OnActiveTagChanged(FGameplayTag Tag, bool bActive);

	UPROPERTY(Transient)
	TObjectPtr<UInputMappingContext> Mapping;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInputAction>> Actions;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BodyMaterial;

	FDelegateHandle TagChangedHandle;
};
