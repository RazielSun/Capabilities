// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapDemoCharacter.h"

#include "Camera/CameraComponent.h"
#include "CapDemoActionCapabilities.h"
#include "CapDemoMovementCapabilities.h"
#include "CapDemoShapes.h"
#include "CapDemoTags.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityInputBinding.h"
#include "Capabilities/CapabilityInputComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "InputAction.h"
#include "InputCoreTypes.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace CapDemoCharacter
{
	const FLinearColor Idle(0.15f, 0.35f, 0.9f);
	const FLinearColor Sprinting(0.95f, 0.75f, 0.1f);
	const FLinearColor Dashing(0.1f, 0.9f, 0.95f);
	const FLinearColor Emoting(0.2f, 0.85f, 0.25f);
	const FLinearColor Stunned(0.95f, 0.12f, 0.1f);

	void AddMapping(UInputMappingContext* Mapping, const UInputAction* Action, FKey Key, bool bSwizzle, bool bNegate)
	{
		FEnhancedActionKeyMapping& Row = Mapping->MapKey(Action, Key);
		if (bSwizzle)
		{
			Row.Modifiers.Add(NewObject<UInputModifierSwizzleAxis>(Mapping));
		}
		if (bNegate)
		{
			Row.Modifiers.Add(NewObject<UInputModifierNegate>(Mapping));
		}
	}
}

ACapDemoCharacter::ACapDemoCharacter(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	// Composition, once: untuned capabilities as classes (every subclass picks them up), created at BeginPlay.
	Capabilities = CreateDefaultSubobject<UCapabilityComponent>(TEXT("Capabilities"));
	Capabilities->AddDefaultCapability<UCapDemoGroundCapability>();
	Capabilities->AddDefaultCapability<UCapDemoMoveCapability>();
	Capabilities->AddDefaultCapability<UCapDemoSprintCapability>();
	Capabilities->AddDefaultCapability<UCapDemoJumpCapability>();
	Capabilities->AddDefaultCapability<UCapDemoDashCapability>();
	Capabilities->AddDefaultCapability<UCapDemoStunCapability>();
	Capabilities->AddDefaultCapability<UCapDemoEmoteCapability>();
	CapabilityInput = CreateDefaultSubobject<UCapabilityInputComponent>(TEXT("CapabilityInput"));
	// The engine's default input classes are the legacy ones in a project without input settings.
	OverrideInputComponentClass = UEnhancedInputComponent::StaticClass();

	GetCapsuleComponent()->InitCapsuleSize(40.0f, 90.0f);
	bUseControllerRotationYaw = false;
	UCharacterMovementComponent* Movement = GetCharacterMovement();
	Movement->bOrientRotationToMovement = true;
	Movement->RotationRate = FRotator(0.0f, 720.0f, 0.0f);
	Movement->MaxWalkSpeed = 450.0f;
	Movement->JumpZVelocity = 600.0f;
	Movement->AirControl = 0.3f;

	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(GetRootComponent());
	CameraBoom->SetUsingAbsoluteRotation(true);
	CameraBoom->SetRelativeRotation(FRotator(-50.0f, 0.0f, 0.0f));
	CameraBoom->TargetArmLength = 1500.0f;
	CameraBoom->bDoCollisionTest = false;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);

	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(GetRootComponent());
	Body->SetRelativeScale3D(FVector(0.8f, 0.8f, 1.8f));
	Body->SetCollisionProfileName(TEXT("NoCollision"));
	Nose = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Nose"));
	Nose->SetupAttachment(Body);
	Nose->SetRelativeLocation(FVector(50.0f, 0.0f, 25.0f));
	Nose->SetRelativeScale3D(FVector(0.4f, 0.25f, 0.1f));
	Nose->SetCollisionProfileName(TEXT("NoCollision"));
}

void ACapDemoCharacter::BeginPlay()
{
	Super::BeginPlay();
	BodyMaterial = CapDemoShapes::Apply(Body, ECapDemoShape::Cylinder, CapDemoCharacter::Idle);
	CapDemoShapes::Apply(Nose, ECapDemoShape::Cube, FLinearColor(0.9f, 0.9f, 0.9f));
	// Presentation observes published state; it never asks a capability directly.
	TagChangedHandle = Capabilities->OnActiveTagChanged.AddUObject(this, &ACapDemoCharacter::OnActiveTagChanged);
}

void ACapDemoCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Capabilities->OnActiveTagChanged.Remove(TagChangedHandle);
	Super::EndPlay(EndPlayReason);
}

FLinearColor ACapDemoCharacter::GetStateColor() const
{
	if (Capabilities->HasActiveTag(CapDemoTags::State_Stunned)) { return CapDemoCharacter::Stunned; }
	if (Capabilities->HasActiveTag(CapDemoTags::State_Dashing)) { return CapDemoCharacter::Dashing; }
	if (Capabilities->HasActiveTag(CapDemoTags::State_Emoting)) { return CapDemoCharacter::Emoting; }
	if (Capabilities->HasActiveTag(CapDemoTags::State_Sprinting)) { return CapDemoCharacter::Sprinting; }
	return CapDemoCharacter::Idle;
}

void ACapDemoCharacter::OnActiveTagChanged(FGameplayTag Tag, bool bActive)
{
	if (BodyMaterial)
	{
		BodyMaterial->SetVectorParameterValue(CapDemoShapes::ColorParameter, GetStateColor());
	}
}

UInputAction* ACapDemoCharacter::MakeAction(const TCHAR* Name, bool bAxis2D)
{
	UInputAction* Action = NewObject<UInputAction>(this, Name);
	Action->ValueType = bAxis2D ? EInputActionValueType::Axis2D : EInputActionValueType::Boolean;
	Actions.Add(Action);
	return Action;
}

void ACapDemoCharacter::CreateInput()
{
	using namespace CapDemoCharacter;
	Actions.Reset();
	UInputAction* Move = MakeAction(TEXT("IA_Move"), true);
	UInputAction* Sprint = MakeAction(TEXT("IA_Sprint"), false);
	UInputAction* Jump = MakeAction(TEXT("IA_Jump"), false);
	UInputAction* Dash = MakeAction(TEXT("IA_Dash"), false);
	UInputAction* Emote = MakeAction(TEXT("IA_Emote"), false);

	Mapping = NewObject<UInputMappingContext>(this, TEXT("IMC_CapDemo"));
	AddMapping(Mapping, Move, EKeys::W, true, false);
	AddMapping(Mapping, Move, EKeys::S, true, true);
	AddMapping(Mapping, Move, EKeys::D, false, false);
	AddMapping(Mapping, Move, EKeys::A, false, true);
	AddMapping(Mapping, Move, EKeys::Gamepad_Left2D, false, false);
	AddMapping(Mapping, Sprint, EKeys::LeftShift, false, false);
	AddMapping(Mapping, Sprint, EKeys::Gamepad_LeftShoulder, false, false);
	AddMapping(Mapping, Jump, EKeys::SpaceBar, false, false);
	AddMapping(Mapping, Jump, EKeys::Gamepad_FaceButton_Bottom, false, false);
	AddMapping(Mapping, Dash, EKeys::Q, false, false);
	AddMapping(Mapping, Dash, EKeys::Gamepad_FaceButton_Right, false, false);
	AddMapping(Mapping, Emote, EKeys::E, false, false);
	AddMapping(Mapping, Emote, EKeys::Gamepad_FaceButton_Top, false, false);
}

void ACapDemoCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	CreateInput();
	const APlayerController* Player = Cast<APlayerController>(GetController());
	const ULocalPlayer* LocalPlayer = Player ? Player->GetLocalPlayer() : nullptr;
	if (UEnhancedInputLocalPlayerSubsystem* Subsystem = LocalPlayer ? LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr)
	{
		Subsystem->AddMappingContext(Mapping, 0);
	}

	// The actor binds input; capabilities only read it. Pulses request a capability, states feed the snapshot.
	auto Pulse = [](UInputAction* Action, TSubclassOf<UBaseCapability> Class)
	{
		FCapabilityInputBinding Row;
		Row.Action = Action;
		Row.CapabilityClass = Class;
		return Row;
	};
	auto State = [](UInputAction* Action, FGameplayTag Tag)
	{
		FCapabilityInputStateBinding Row;
		Row.Action = Action;
		Row.InputTag = Tag;
		return Row;
	};
	const TArray<FCapabilityInputBinding> Pulses = {Pulse(Actions[2], UCapDemoJumpCapability::StaticClass()),
		Pulse(Actions[3], UCapDemoDashCapability::StaticClass()), Pulse(Actions[4], UCapDemoEmoteCapability::StaticClass())};
	const TArray<FCapabilityInputStateBinding> States = {State(Actions[0], CapDemoTags::Input_Move),
		State(Actions[1], CapDemoTags::Input_Sprint)};
	CapabilityInput->BindInput(Cast<UEnhancedInputComponent>(PlayerInputComponent), Pulses, States);
}
