// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityInputComponent.h"
#include "Capabilities/CapabilitySystem.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "InputActionValue.h"

#include "CapabilitiesTestTypes.generated.h"

/** Stand-in claim instigator the tests can invalidate (MarkAsGarbage) to trigger claim pruning. */
UCLASS(HideDropdown)
class UCapTestInstigator : public UObject
{
	GENERATED_BODY()
};

/** Records the Blueprint active-tag delegate's edges (bound like a Blueprint event: a UFUNCTION). */
UCLASS(HideDropdown)
class UCapTestTagListener : public UObject
{
	GENERATED_BODY()

public:
	TArray<TPair<FGameplayTag, bool>> Edges;

	UFUNCTION()
	void OnTagChanged(FGameplayTag Tag, bool bActive) { Edges.Emplace(Tag, bActive); }
};

USTRUCT()
struct FCapTestPayload
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/** Probe capability: scripted from the test, counts every lifecycle edge. */
UCLASS(Abstract, HideDropdown)
class UCapProbe : public UBaseCapability
{
	GENERATED_BODY()

public:
	bool bWant = false;
	bool bUseRequest = false;
	FGameplayTag BlockTagWhenActive;
	/** Published (AddActiveTag) while active. */
	FGameplayTag PublishTagWhenActive;
	TSubclassOf<UBaseCapability> RemoveOnTick;
	TSubclassOf<UBaseCapability> RemoveOnInput;
	int32 Activations = 0;
	int32 Deactivations = 0;
	int32 Ticks = 0;
	int32 Inputs = 0;
	TArray<FString>* OrderLog = nullptr;
	int32 PayloadToSend = 0;
	int32 ReceivedPayload = -1;
	int32 EventsReceived = 0;
	int32 LastEventValue = -1;
	ECapabilityPhase* PhaseProbe = nullptr;
	/** Deactivates in the frame it activated (no TickActive). */
	bool bOneShot = false;
	/** OnDeactivated leaves BlockTagWhenActive claimed (a capability whose hooks forget their cleanup). */
	bool bLeakBlock = false;
	/** Activates on this input's started edge and consumes it. */
	FGameplayTag ConsumeInputTag;
	/** OnActivated mutations: add a class, remove a capability (may be this one), destroy the owner. */
	TSubclassOf<UBaseCapability> AddOnActivate;
	UBaseCapability* RemoveOnActivate = nullptr;
	bool bDestroyOwnerOnActivate = false;
	/** TickActive requests this capability (a request made from inside a frame). */
	UBaseCapability* RequestOnTick = nullptr;
	/** TickActive ticks the system again (re-entrant tick, must be refused). */
	bool bTickSystemOnTick = false;
	/** Activates while this input is held (IsActioning) and ends when it is not (0.6.6 wake specs). */
	FGameplayTag HeldInputTag;
	/** Runs in TickActive: a scripted event in the middle of a capability frame. */
	TFunction<void()> TickHook;
	/** Frame serials of every activation and deactivation (0.6.6 wake specs compare polled and sleeping twins). */
	TArray<uint64> ActivationSerials;
	TArray<uint64> DeactivationSerials;
	/** WasActivationRequestedThisFrame as ShouldActivate saw it the last time it ran. */
	mutable bool bLastAskWasRequest = false;
	/** Frame serial of every ShouldActivate call (0.6.7 poll interval specs). */
	mutable TArray<uint64> AskSerials;

	mutable int32 ShouldActivateCalls = 0;
	/** bUseRequest: seconds the capability stays active (default: until removed). */
	float RequestHold = 1.0e9f;
	void SetDeactivateWhenBlocked(bool bValue) { bDeactivateWhenBlocked = bValue; }
	void SetRequestOnly(bool bValue) { bActivatesOnRequestOnly = bValue; }
	void SetSleepsUntilWokenFlag(bool bValue) { bSleepsUntilWoken = bValue; }
	void AddWakeTag(FGameplayTag Tag) { WakeTagsForTest.AddTag(Tag); OnWakeSourcesChanged(); }
	void AddWakeInputTag(FGameplayTag Tag) { WakeInputTagsForTest.AddTag(Tag); OnWakeSourcesChanged(); }
	FGameplayTagContainer WakeTagsForTest;
	FGameplayTagContainer WakeInputTagsForTest;
	virtual void GetWakeTags(FGameplayTagContainer& OutTags) const override { OutTags.AppendTags(WakeTagsForTest); }
	virtual void GetWakeInputTags(FGameplayTagContainer& OutTags) const override { OutTags.AppendTags(WakeInputTagsForTest); }
	uint64 FrameSerialNow() const
	{
		const UWorld* World = GetWorld();
		const UCapabilitySystem* System = World ? World->GetSubsystem<UCapabilitySystem>() : nullptr;
		return System ? System->GetFrameSerial() : 0;
	}
	void SetPollInterval(float Seconds) { InactivePollInterval = Seconds; }
	void SetNetMode(ECapabilityNetMode Mode) { NetMode = Mode; }
	void SetAllowEventsWhileInactive(bool bValue) { bAllowEventsWhileInactive = bValue; }
	void SetDebugCategory(FName Category) { DebugCategory = Category; }
	void FireEvent(int32 Value) { CrumbEvent(TEXT("Probe"), FInstancedStruct::Make(FCapTestPayload{Value})); }
	bool LastDeactivationBlocked() const { return GetDeactivationParams().bBlocked; }
	bool LastDeactivationRequirementsLost() const { return GetDeactivationParams().bRequirementsLost; }
	void SetRequirements(const TArray<FGameplayTag>& Required, const TArray<FGameplayTag>& Excluded, bool bDeactivateWhenLost)
	{
		ActivationRequiredTags = FGameplayTagContainer::CreateFromArray(Required);
		ActivationBlockedTags = FGameplayTagContainer::CreateFromArray(Excluded);
		bDeactivateWhenRequirementsLost = bDeactivateWhenLost;
		OnActivationRequirementsChanged();
	}
	void SetActivationQuery(const FGameplayTagQuery& Query) { ActivationQuery = Query; OnActivationRequirementsChanged(); }

	void Configure(ECapabilityTickGroup Group, int32 Order, const TArray<FGameplayTag>& Tags)
	{
		TickGroup = Group;
		TickGroupOrder = Order;
		for (const FGameplayTag& Tag : Tags)
		{
			CapabilityTags.AddTag(Tag);
		}
	}
	bool ProbeBlockedNow() const { return IsBlockedNow(); }

protected:
	virtual bool ShouldActivate() const override
	{
		++ShouldActivateCalls;
		bLastAskWasRequest = WasActivationRequestedThisFrame();
		AskSerials.Add(FrameSerialNow());
		if (HeldInputTag.IsValid())
		{
			return GetCapabilityInput() && GetCapabilityInput()->IsActioning(HeldInputTag);
		}
		if (ConsumeInputTag.IsValid())
		{
			return GetCapabilityInput() && GetCapabilityInput()->WasActionStarted(ConsumeInputTag);
		}
		return bUseRequest ? WasActivationRequestedThisFrame() : bWant;
	}
	virtual bool ShouldDeactivate() const override
	{
		if (HeldInputTag.IsValid())
		{
			return bOneShot || !GetCapabilityInput() || !GetCapabilityInput()->IsActioning(HeldInputTag);
		}
		return bOneShot || (bUseRequest ? GetActiveDuration() >= RequestHold : !bWant);
	}
	virtual void PreActivation(FCapabilityActivationParams& Params) const override
	{
		if (PayloadToSend != 0)
		{
			Params.Payload = FInstancedStruct::Make(FCapTestPayload{PayloadToSend});
		}
	}
	virtual void OnCrumbEvent(FName EventName, const FInstancedStruct& Payload) override
	{
		++EventsReceived;
		if (const FCapTestPayload* Data = Payload.GetPtr<FCapTestPayload>())
		{
			LastEventValue = Data->Value;
		}
	}
	virtual void OnActivated() override
	{
		++Activations;
		ActivationSerials.Add(FrameSerialNow());
		if (const FCapTestPayload* Data = GetActivationParams().Payload.GetPtr<FCapTestPayload>())
		{
			ReceivedPayload = Data->Value;
		}
		if (BlockTagWhenActive.IsValid())
		{
			GetCapabilityComponent()->BlockCapabilities(BlockTagWhenActive, this);
		}
		if (PublishTagWhenActive.IsValid())
		{
			GetCapabilityComponent()->AddActiveTag(PublishTagWhenActive, this);
		}
		if (ConsumeInputTag.IsValid())
		{
			GetCapabilityInput()->ConsumeAction(ConsumeInputTag, this);
		}
		RunActivationMutations();
	}
	void RunActivationMutations()
	{
		UCapabilityComponent* Comp = GetCapabilityComponent();
		if (AddOnActivate)
		{
			Comp->AddCapability(AddOnActivate);
		}
		if (RemoveOnActivate)
		{
			Comp->RemoveCapability(RemoveOnActivate);
		}
		if (bDestroyOwnerOnActivate && GetOwnerActor())
		{
			GetOwnerActor()->Destroy();
		}
	}
	virtual void OnDeactivated() override
	{
		++Deactivations;
		DeactivationSerials.Add(FrameSerialNow());
		if (BlockTagWhenActive.IsValid() && !bLeakBlock && GetCapabilityComponent())
		{
			GetCapabilityComponent()->UnblockCapabilities(BlockTagWhenActive, this);
		}
		if (PublishTagWhenActive.IsValid() && GetCapabilityComponent())
		{
			GetCapabilityComponent()->RemoveActiveTag(PublishTagWhenActive, this);
		}
	}
	virtual void TickActive(float DeltaTime) override
	{
		++Ticks;
		if (TickHook)
		{
			TickHook();
		}
		if (RequestOnTick)
		{
			RequestOnTick->RequestActivation();
		}
		if (bTickSystemOnTick)
		{
			GetWorld()->GetSubsystem<UCapabilitySystem>()->TickCapabilities(DeltaTime);
		}
		if (OrderLog)
		{
			OrderLog->Add(GetClass()->GetName());
		}
		if (RemoveOnTick)
		{
			UCapabilityComponent* Comp = GetCapabilityComponent();
			TSubclassOf<UBaseCapability> Victim = RemoveOnTick;
			RemoveOnTick = nullptr;
			Comp->RemoveCapability(Comp->FindCapability(Victim));
		}
	}
	virtual void HandleInput(FGameplayTag InputTag, const FInputActionValue& Value) override
	{
		++Inputs;
		if (RemoveOnInput)
		{
			UCapabilityComponent* Comp = GetCapabilityComponent();
			TSubclassOf<UBaseCapability> Victim = RemoveOnInput;
			RemoveOnInput = nullptr;
			Comp->RemoveCapability(Comp->FindCapability(Victim));
		}
	}
};

UCLASS(HideDropdown) class UCapProbeA : public UCapProbe { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapProbeB : public UCapProbe { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapProbeC : public UCapProbe { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapProbeD : public UCapProbe { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapProbeE : public UCapProbe { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapProbeF : public UCapProbe { GENERATED_BODY() };

/** Crumb capabilities from their constructor: for DefaultCapabilities (created in BeginPlay) and runtime grants. */
UCLASS(HideDropdown) class UCapProbeCrumbA : public UCapProbe { GENERATED_BODY() public: UCapProbeCrumbA() { NetMode = ECapabilityNetMode::Crumb; } };
UCLASS(HideDropdown) class UCapProbeCrumbB : public UCapProbe { GENERATED_BODY() public: UCapProbeCrumbB() { NetMode = ECapabilityNetMode::Crumb; } };
UCLASS(HideDropdown) class UCapProbeCrumbC : public UCapProbe { GENERATED_BODY() public: UCapProbeCrumbC() { NetMode = ECapabilityNetMode::Crumb; } };

/**
 * Benchmark capability: cheap predicate, cheap active tick, two tags.
 * bUseRequest: activates only on RequestActivation() and stops after RequestHold seconds (abilities, emotes, actions).
 */
UCLASS(Abstract, HideDropdown)
class UCapBench : public UBaseCapability
{
	GENERATED_BODY()

public:
	bool bWant = false;
	bool bUseRequest = false;
	float RequestHold = 0.2f;
	float Accum = 0.0f;
	void Configure(ECapabilityTickGroup Group, int32 Order, FGameplayTag A, FGameplayTag B)
	{
		TickGroup = Group;
		TickGroupOrder = Order;
		CapabilityTags.AddTag(A);
		CapabilityTags.AddTag(B);
	}
	static constexpr bool bHasRequestOnly = true;
	void SetRequestOnly(bool bValue) { bActivatesOnRequestOnly = bValue; }
	void SetPollInterval(float Seconds) { InactivePollInterval = Seconds; }

protected:
	virtual bool ShouldActivate() const override { return bUseRequest ? WasActivationRequestedThisFrame() : bWant; }
	virtual bool ShouldDeactivate() const override { return bUseRequest ? GetActiveDuration() >= RequestHold : !bWant; }
	virtual void TickActive(float DeltaTime) override { Accum += DeltaTime * 1.0001f; }
};

/** Capabilities.Perf.Stress: a bench capability that may declare requirements and claim tags while active. */
UCLASS(HideDropdown)
class UCapStress : public UCapBench
{
	GENERATED_BODY()

public:
	/** Blocked (for others) and published while active; invalid = none. */
	FGameplayTag BlockWhileActive;
	FGameplayTag PublishWhileActive;
	void SetRequirements(const TArray<FGameplayTag>& Required, const TArray<FGameplayTag>& Excluded)
	{
		ActivationRequiredTags = FGameplayTagContainer::CreateFromArray(Required);
		ActivationBlockedTags = FGameplayTagContainer::CreateFromArray(Excluded);
		OnActivationRequirementsChanged();
	}

protected:
	virtual void OnActivated() override
	{
		if (BlockWhileActive.IsValid())
		{
			GetCapabilityComponent()->BlockCapabilities(BlockWhileActive, this);
		}
		if (PublishWhileActive.IsValid())
		{
			GetCapabilityComponent()->AddActiveTag(PublishWhileActive, this);
		}
	}
	virtual void OnDeactivated() override
	{
		if (UCapabilityComponent* Component = GetCapabilityComponent())
		{
			if (BlockWhileActive.IsValid())
			{
				Component->UnblockCapabilities(BlockWhileActive, this);
			}
			if (PublishWhileActive.IsValid())
			{
				Component->RemoveActiveTag(PublishWhileActive, this);
			}
		}
	}
};

UCLASS(HideDropdown) class UCapStress0 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress1 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress2 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress3 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress4 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress5 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress6 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress7 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress8 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress9 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress10 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress11 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress12 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress13 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress14 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress15 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress16 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress17 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress18 : public UCapStress { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapStress19 : public UCapStress { GENERATED_BODY() };

UCLASS(HideDropdown) class UCapBench0 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench1 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench2 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench3 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench4 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench5 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench6 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench7 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench8 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench9 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench10 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench11 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench12 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench13 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench14 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench15 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench16 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench17 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench18 : public UCapBench { GENERATED_BODY() };
UCLASS(HideDropdown) class UCapBench19 : public UCapBench { GENERATED_BODY() };

UCLASS(NotPlaceable, HideDropdown)
class ACapTestActor : public AActor
{
	GENERATED_BODY()

public:
	ACapTestActor()
	{
		PrimaryActorTick.bCanEverTick = false;
		Caps = CreateDefaultSubobject<UCapabilityComponent>(TEXT("Caps"));
		Input = CreateDefaultSubobject<UCapabilityInputComponent>(TEXT("Input"));
	}

	UPROPERTY()
	TObjectPtr<UCapabilityComponent> Caps;

	UPROPERTY()
	TObjectPtr<UCapabilityInputComponent> Input;
};

/** Constructor-authored composition: one default class (UCapProbeA) and one configured instance (UCapProbeB). */
UCLASS(NotPlaceable, HideDropdown)
class ACapTestAuthoredActor : public ACapTestActor
{
	GENERATED_BODY()

public:
	static constexpr float ConfiguredHold = 37.0f;

	ACapTestAuthoredActor(const FObjectInitializer& ObjectInitializer)
		: Super()
	{
		Caps->AddDefaultCapability<UCapProbeA>();
		UCapProbeB* Configured = Caps->CreateDefaultCapability<UCapProbeB>(ObjectInitializer, TEXT("ConfiguredCapability"));
		Configured->RequestHold = ConfiguredHold;
	}
};

