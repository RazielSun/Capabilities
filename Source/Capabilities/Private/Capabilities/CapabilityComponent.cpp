// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
// UCapabilityComponent, local half: lifecycle, composition, claims, input routing. Network: CapabilityComponentNet.cpp.

#include "Capabilities/CapabilityComponent.h"

#include "Algo/BinarySearch.h"
#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityComposition.h"
#include "Capabilities/CapabilityNetLog.h"
#include "Capabilities/CapabilitySystem.h"
#include "Capabilities/CapabilityTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "InputActionValue.h"
#include "Misc/Crc.h"
#include "UObject/ObjectKey.h"

namespace CapabilityNetCVars
{
	extern float CompositionGrace; // CapabilityComponentNet.cpp
}

UCapabilityComponent::UCapabilityComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}


void UCapabilityComponent::BeginPlay()
{
	Super::BeginPlay();
	if (bEndingPlay)
	{
		// Played before (a streamed level shown again): EndPlay left the component and its authored capabilities
		// marked as ending, so nothing would add, register or update. This play starts from scratch.
		bEndingPlay = false;
		bRegistered = false;
		for (UBaseCapability* Capability : InstancedCapabilities)
		{
			if (Capability)
			{
				Capability->ResetForNewPlay();
			}
		}
		UE_LOG(LogCapabilities, Log, TEXT("Capability component on %s begins play again."), *GetNameSafe(GetOwner()));
	}
	bBeganPlay = true;
	if (!ValidateSoleComponent())
	{
		for (UBaseCapability* Capability : Capabilities)
		{
			if (Capability)
			{
				Capability->Shutdown();
			}
		}
		Capabilities.Empty();
		return;
	}

	const UWorld* World = GetWorld();
	bNetworked = World && World->GetNetMode() != NM_Standalone && GetOwner() && GetOwner()->GetIsReplicated();

	CapabilitySystem = World ? World->GetSubsystem<UCapabilitySystem>() : nullptr;
	if (!CapabilitySystem)
	{
		UE_LOG(LogCapabilities, Warning, TEXT("Capability component on %s has no supported world system."), *GetNameSafe(GetOwner()));
	}
	else
	{
		CapabilitySystem->RegisterComponent(this);
	}

	// One table build at the end: the default capabilities are the initial composition, not a change of it (a change
	// would make this actor send full ids for CompositionGrace seconds, forever for a short-lived projectile).
	bInBeginPlay = true;
	for (TSubclassOf<UBaseCapability> CapabilityClass : DefaultCapabilities)
	{
		// A tuned instance of the same exact class wins over the bare class declaration.
		const bool bInstanced = InstancedCapabilities.ContainsByPredicate(
			[CapabilityClass](const UBaseCapability* Instance) { return Instance && Instance->GetClass() == CapabilityClass; });
		if (!bInstanced)
		{
			AddCapability(CapabilityClass);
		}
	}
	for (UBaseCapability* Capability : InstancedCapabilities)
	{
		AcceptCapability(Capability, true);
	}
	bInBeginPlay = false;
	RegisterAcceptedCapabilities();
	RebuildCrumbTable();
	CapabilityComposition::WarnDroppedNative(*this);

	if (bNetworked)
	{
		AActor* Owner = GetOwner();
		bStartedRemote = !Owner->HasAuthority();
		if (Owner->HasAuthority())
		{
			APlayerState* Resolved = ResolveControlPlayer();
			LastResolvedControl = FObjectKey(Resolved);
			ControlState.Player = Resolved;
			ControlState.Epoch = 1;
			Snapshot.bValid = true;
			Snapshot.Epoch = ControlState.Epoch;
			if (APawn* Pawn = Cast<APawn>(Owner))
			{
				// Possession can happen anywhere in the frame (timers, PostPhysics): follow it in the same frame.
				Pawn->ReceiveControllerChangedDelegate.AddDynamic(this, &UCapabilityComponent::OnPawnControllerChanged);
			}
		}
		Playback.Epoch = ControlState.Epoch;
		PreviousSendEpoch = ControlState.Epoch;
		ControlCacheSerial = 0;
		bHadControl = ComputeHasControl();
		bScheduleControl = bHadControl;
		if (CapabilitySystem)
		{
			CapabilitySystem->RegisterNetComponent(this);
		}
		// Replicated state that arrived with the actor, before BeginPlay knew the net mode.
		if (bSnapshotPendingApply)
		{
			bSnapshotPendingApply = false;
			OnRep_Snapshot();
		}
		// Batches that arrived with the actor, before BeginPlay: play them after the snapshot.
		TArray<FCapabilityCrumbBatch> Early = MoveTemp(PreBeginPlayBatches);
		PreBeginPlayBatches.Reset();
		for (FCapabilityCrumbBatch& Batch : Early)
		{
			ReceiveBatch(Batch, true);
		}
		TryApplyServerBlocks();
	}
}

void UCapabilityComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (bNetworked && bBeganPlay && EndPlayReason == EEndPlayReason::Destroyed)
	{
		// The engine refuses RPCs from an actor being destroyed: crumbs still pending here are lost for everyone else.
		for (const FCapabilityCrumb& Crumb : Outgoing)
		{
			LogCrumb(TEXT("lost-destroy"), Crumb);
		}
		if (!Outgoing.IsEmpty())
		{
			UE_LOG(LogCapabilities, Warning, TEXT("%s destroyed with %d unsent crumbs; use DestroyOwnerAfterCrumbs()."), *GetNameSafe(GetOwner()), Outgoing.Num());
		}
		// A remote side plays what it already received instead of dropping it with the actor.
		ApplyAllIncoming();
	}
	if (bNetworked && GetOwner() && GetOwner()->HasAuthority())
	{
		if (APawn* Pawn = Cast<APawn>(GetOwner()))
		{
			Pawn->ReceiveControllerChangedDelegate.RemoveDynamic(this, &UCapabilityComponent::OnPawnControllerChanged);
		}
	}
	bEndingPlay = true;
	TArray<TObjectPtr<UBaseCapability>> CapabilitiesToShutdown = Capabilities;
	for (UBaseCapability* Capability : CapabilitiesToShutdown)
	{
		if (Capability)
		{
			if (CapabilitySystem)
			{
				CapabilitySystem->UnregisterCapability(Capability);
			}
			Capability->bPendingRemoval = true;
			Capability->Shutdown();
			RemoveClaimsBy(Capability);
		}
	}
	Capabilities.Empty();
	CrumbTable.Reset();
	if (CapabilitySystem)
	{
		CapabilitySystem->UnregisterComponent(this);
		CapabilitySystem = nullptr;
	}
	Outgoing.Reset();
	Playback.Queue.Reset();
	Super::EndPlay(EndPlayReason);
}

void UCapabilityComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (!bBeganPlay && !PreBeginPlayBatches.IsEmpty())
	{
		// Destroyed before it began play (its client was still loading the map): nothing ever showed, nothing to replay.
		int32 Crumbs = 0;
		for (const FCapabilityCrumbBatch& Batch : PreBeginPlayBatches)
		{
			Crumbs += Batch.Crumbs.Num();
		}
		CapabilityNetLog::LogNote(this, FString::Printf(TEXT("dropped-before-beginplay batches=%d crumbs=%d"), PreBeginPlayBatches.Num(), Crumbs));
		PreBeginPlayBatches.Reset();
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

UBaseCapability* UCapabilityComponent::AddCapability(TSubclassOf<UBaseCapability> CapabilityClass)
{
	check(IsInGameThread());
	if (bEndingPlay || (bBeganPlay && !bRegistered) || !CapabilityClass ||
		CapabilityClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return nullptr;
	}
	if (UBaseCapability* Existing = FindCapability(CapabilityClass))
	{
		return Existing;
	}

	UBaseCapability* NewCapability = NewObject<UBaseCapability>(this, CapabilityClass);
	UBaseCapability* Accepted = AcceptCapability(NewCapability, false);
	if (Accepted && bBeganPlay && bRegistered && CapabilitySystem)
	{
		CapabilitySystem->RegisterCapability(Accepted);
		if (!bInBeginPlay)
		{
			RebuildCrumbTable();
		}
		if (bNetworked && GetOwner() && GetOwner()->HasActorBegunPlay())
		{
			UE_LOG(LogCapabilities, Verbose, TEXT("Runtime AddCapability %s on networked %s: every machine must add it too."),
				*GetNameSafe(CapabilityClass), *GetNameSafe(GetOwner()));
		}
	}
	return Accepted;
}

bool UCapabilityComponent::RequestCapability(TSubclassOf<UBaseCapability> CapabilityClass)
{
	check(IsInGameThread());
	if (UBaseCapability* Capability = FindCapability(CapabilityClass))
	{
		Capability->RequestActivation();
		return true;
	}

	if (CapabilityClass)
	{
		UE_LOG(LogCapabilities, Warning, TEXT("Cannot request missing capability class %s on %s; input never changes composition."),
			*GetNameSafe(CapabilityClass), *GetNameSafe(GetOwner()));
	}
	return false;
}

UBaseCapability* UCapabilityComponent::FindCapability(TSubclassOf<UBaseCapability> CapabilityClass) const
{
	if (!CapabilityClass)
	{
		return nullptr;
	}
	for (UBaseCapability* Capability : Capabilities)
	{
		if (Capability && Capability->GetClass() == CapabilityClass)
		{
			return Capability;
		}
	}
	return nullptr;
}

UBaseCapability* UCapabilityComponent::FindCapabilityByNetId(uint32 InNetId) const
{
	for (UBaseCapability* Capability : Capabilities)
	{
		if (Capability && Capability->NetId == InNetId)
		{
			return Capability;
		}
	}
	return nullptr;
}

void UCapabilityComponent::RouteInput(FGameplayTag InputTag, const FInputActionValue& Value)
{
	check(IsInGameThread());
	if (!InputTag.IsValid())
	{
		return;
	}
	const TArray<UBaseCapability*, TInlineAllocator<32>> CapabilitiesToRoute(Capabilities);
	for (UBaseCapability* Capability : CapabilitiesToRoute)
	{
		// Only capabilities no blocker holds get input, active or not: an active one that a blocker holds (movement
		// during a slide) must not act on it either. Its own claims never count (the slide itself still gets input).
		// Its held state lives in the input component, which is updated
		// before routing, so nothing is lost while it is blocked.
		// A capability removed by an earlier handler has bPendingRemoval set and its component cleared.
		if (Capability && Capability->CapabilityComp == this && !Capability->bPendingRemoval && CanActivate(Capability))
		{
			Capability->HandleInput(InputTag, Value);
		}
	}
}

void UCapabilityComponent::RemoveCapability(UBaseCapability* Capability)
{
	check(IsInGameThread());
	if (!Capability)
	{
		return;
	}
	if (!Capabilities.Contains(Capability))
	{
		UE_LOG(LogCapabilities, Warning, TEXT("Cannot remove capability %s not owned by %s."), *GetNameSafe(Capability), *GetName());
		return;
	}

	Capability->bPendingRemoval = true;
	bWakeIndexDirty = true; // before its claims are released: their edges must not reach it through a stale index
	if (CapabilitySystem)
	{
		CapabilitySystem->UnregisterCapability(Capability);
	}
	Capability->Shutdown();
	RemoveClaimsBy(Capability);
	Capabilities.RemoveSingle(Capability);
	if (bCrumbTableBuilt)
	{
		RebuildCrumbTable();
	}
}

bool UCapabilityComponent::CanActivate(const UBaseCapability* Capability) const
{
	if (!Capability)
	{
		return false;
	}
	if (Capability->CapabilityComp == this)
	{
		// Cached until a blocker claim changes: the generation is next to the flags the schedule already read, so no
		// HasBlocks() look into the claim map first (an empty map keeps its generation, and the cached verdict).
		return !Capability->IsBlockedByClaims(Claims);
	}
	if (!Claims.HasBlocks())
	{
		return true;
	}
	// A capability of another component asks about this one's claims: same matcher, no cache.
	TArray<FGameplayTag, TInlineAllocator<8>> Expanded;
	FCapabilityTagClaims::ExpandWithParents(Capability->GetCapabilityTags(), Expanded);
	return !Claims.FindMatchingBlocks(Expanded, Capability);
}

bool UCapabilityComponent::IsBlocked(FGameplayTag Tag) const { return Claims.IsTagBlocked(Tag); }
bool UCapabilityComponent::HasActiveTag(FGameplayTag Tag) const { return Claims.HasActiveTag(Tag); }

bool UCapabilityComponent::IsCapabilityActive(TSubclassOf<UBaseCapability> CapabilityClass) const
{
	if (!CapabilityClass)
	{
		return false;
	}
	const UBaseCapability* Derived = nullptr;
	for (const UBaseCapability* Capability : Capabilities)
	{
		if (!Capability)
		{
			continue;
		}
		if (Capability->GetClass() == CapabilityClass)
		{
			return Capability->IsActive();
		}
		if (!Derived && Capability->IsA(CapabilityClass))
		{
			Derived = Capability;
		}
	}
	return Derived && Derived->IsActive();
}

void UCapabilityComponent::BroadcastActiveTagChanged(FGameplayTag Tag, bool bActive)
{
	// Wakes first: they run no user code, so the index cannot change under them (listeners may change the composition).
	WakeOnTagEdge(Tag);
	OnActiveTagChanged.Broadcast(Tag, bActive);
	if (OnActiveTagChangedBP.IsBound())
	{
		OnActiveTagChangedBP.Broadcast(Tag, bActive);
	}
}

bool UCapabilityComponent::ValidateClaim(FGameplayTag Tag, UObject* Instigator, const TCHAR* ClaimKind) const
{
	if (!Tag.IsValid() || !Instigator)
	{
		UE_LOG(LogCapabilities, Warning, TEXT("Ignoring invalid %s claim on %s."), ClaimKind, *GetName());
		return false;
	}
	return true;
}

void UCapabilityComponent::BlockCapabilities(FGameplayTag Tag, UObject* Instigator)
{
	check(IsInGameThread());
	if (ValidateClaim(Tag, Instigator, TEXT("blocker")))
	{
		Claims.AddBlock(Tag, Instigator);
	}
}

void UCapabilityComponent::UnblockCapabilities(FGameplayTag Tag, UObject* Instigator)
{
	check(IsInGameThread());
	if (Tag.IsValid() && Instigator)
	{
		Claims.RemoveBlock(Tag, Instigator);
	}
}

void UCapabilityComponent::AddActiveTag(FGameplayTag Tag, UObject* Instigator)
{
	check(IsInGameThread());
	if (ValidateClaim(Tag, Instigator, TEXT("active tag")) && Claims.AddActive(Tag, Instigator))
	{
		BroadcastActiveTagChanged(Tag, true);
	}
}

void UCapabilityComponent::RemoveActiveTag(FGameplayTag Tag, UObject* Instigator)
{
	check(IsInGameThread());
	if (Tag.IsValid() && Instigator && Claims.RemoveActive(Tag, Instigator))
	{
		BroadcastActiveTagChanged(Tag, false);
	}
}

UBaseCapability* UCapabilityComponent::AcceptCapability(UBaseCapability* Candidate, bool bWarnOnDuplicate)
{
	if (!Candidate)
	{
		return nullptr;
	}
	for (UBaseCapability* Existing : Capabilities)
	{
		if (Existing && Existing->GetClass() == Candidate->GetClass())
		{
			if (bWarnOnDuplicate)
			{
				UE_LOG(LogCapabilities, Warning, TEXT("Duplicate authored capability class %s on %s."), *GetNameSafe(Candidate->GetClass()), *GetName());
			}
			return Existing;
		}
	}
	Candidate->NetId = FCrc::StrCrc32(*Candidate->GetClass()->GetPathName());
	if (Candidate->NetId == 0)
	{
		Candidate->NetId = 1;
	}
	if (const UBaseCapability* Clash = FindCapabilityByNetId(Candidate->NetId))
	{
		UE_LOG(LogCapabilities, Error, TEXT("Capability net id clash on %s: %s and %s."), *GetNameSafe(GetOwner()),
			*GetNameSafe(Clash->GetClass()), *GetNameSafe(Candidate->GetClass()));
	}
	Capabilities.Add(Candidate);
	Candidate->Initialize(GetOwner(), this);
	bWakeIndexDirty = true;
	return Candidate;
}

bool UCapabilityComponent::ValidateSoleComponent()
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return false;
	}
	TInlineComponentArray<UCapabilityComponent*> Components(Owner);
	// Every sibling, not only those before this one in the array.
	for (UCapabilityComponent* Component : Components)
	{
		if (Component == this)
		{
			continue;
		}
		if (Component && Component->bRegistered)
		{
			UE_LOG(LogCapabilities, Error, TEXT("Only one UCapabilityComponent may own capabilities on %s."), *GetNameSafe(Owner));
			return false;
		}
	}
	bRegistered = true;
	return true;
}

void UCapabilityComponent::RebuildCrumbTable()
{
	TArray<uint32> OldIds;
	if (bCrumbTableBuilt)
	{
		// Still valid here: a removed capability is unreferenced but not collected yet.
		OldIds.Reserve(CrumbTable.Num());
		for (const UBaseCapability* Capability : CrumbTable)
		{
			OldIds.Add(Capability->GetNetId());
		}
	}
	CrumbTable.Reset();
	for (UBaseCapability* Capability : Capabilities)
	{
		if (Capability)
		{
			Capability->CrumbIndex = INDEX_NONE;
			if (Capability->GetNetMode() == ECapabilityNetMode::Crumb)
			{
				CrumbTable.Add(Capability);
			}
		}
	}
	CrumbTable.Sort([](const UBaseCapability& Left, const UBaseCapability& Right) { return Left.GetNetId() < Right.GetNetId(); });
	uint32 Crc = 0;
	for (int32 Index = 0; Index < CrumbTable.Num(); ++Index)
	{
		CrumbTable[Index]->CrumbIndex = Index;
		const uint32 NetId = CrumbTable[Index]->GetNetId();
		Crc = FCrc::MemCrc32(&NetId, sizeof(NetId), Crc);
	}
	const uint16 NewHash = static_cast<uint16>((Crc ^ (Crc >> 16)) & 0xFFFF);
	if (bCrumbTableBuilt && NewHash != CompositionHash)
	{
		// Other machines may apply the same change a little later: send full ids until they have caught up, and keep
		// understanding their compact ids of the previous composition meanwhile.
		CompositionChangedTime = FPlatformTime::Seconds();
		PreviousCompositionHash = CompositionHash;
		PreviousCrumbIds = MoveTemp(OldIds);
		PreviousCompositionUntil = CompositionChangedTime + CapabilityNetCVars::CompositionGrace;
		bSnapshotDirty = true;
		bSnapshotStateDirty = true;
	}
	CompositionHash = NewHash;
	bCrumbTableBuilt = true;
}

UBaseCapability* UCapabilityComponent::FindCrumbCapability(uint32 NetId) const
{
	const int32 Index = Algo::LowerBoundBy(CrumbTable, NetId, [](const UBaseCapability* Capability) { return Capability->GetNetId(); });
	return CrumbTable.IsValidIndex(Index) && CrumbTable[Index]->GetNetId() == NetId ? CrumbTable[Index] : nullptr;
}

void UCapabilityComponent::RegisterAcceptedCapabilities()
{
	if (!CapabilitySystem)
	{
		return;
	}
	for (UBaseCapability* Capability : Capabilities)
	{
		CapabilitySystem->RegisterCapability(Capability);
	}
}

void UCapabilityComponent::PruneStaleClaims()
{
	check(IsInGameThread());
	Claims.PruneStale(*GetName(), [this](FGameplayTag Tag) { BroadcastActiveTagChanged(Tag, false); });
}

void UCapabilityComponent::RemoveClaimsBy(UObject* Instigator)
{
	Claims.RemoveAllBy(Instigator, *GetName(), [this](FGameplayTag Tag) { BroadcastActiveTagChanged(Tag, false); });
}

void UCapabilityComponent::WakeAllCapabilities()
{
	for (UBaseCapability* Capability : Capabilities)
	{
		if (Capability)
		{
			Capability->WakeSlot(); // no decision of its own: each re-evaluates where it decides
		}
	}
}

void UCapabilityComponent::RebuildWakeIndex()
{
	bWakeIndexDirty = false;
	TagWakes.Reset();
	InputWakes.Reset();
	for (UBaseCapability* Capability : Capabilities)
	{
		if (!Capability || Capability->bPendingRemoval)
		{
			continue;
		}
		auto AddTags = [Capability](TArray<FWakeEntry>& Into, TConstArrayView<FGameplayTag> Tags)
		{
			for (const FGameplayTag& Tag : Tags)
			{
				if (Tag.IsValid())
				{
					Into.Add({Tag, Capability});
				}
			}
		};
		FGameplayTagContainer Declared;
		Capability->GetWakeTags(Declared);
		AddTags(TagWakes, Declared.GetGameplayTagArray());
		Declared.Reset();
		Capability->GetWakeInputTags(Declared);
		AddTags(InputWakes, Declared.GetGameplayTagArray());
		if (Capability->bSleepsUntilWoken)
		{
			// Its requirements are part of what it decides on: an edge of any of their tags can change the verdict.
			AddTags(TagWakes, Capability->ActivationRequiredTags.GetGameplayTagArray());
			AddTags(TagWakes, Capability->ActivationBlockedTags.GetGameplayTagArray());
			AddTags(TagWakes, Capability->ActivationQuery.GetGameplayTagArray());
		}
	}
	bHasTagWakes = !TagWakes.IsEmpty();
	bHasInputWakes = !InputWakes.IsEmpty();
}

void UCapabilityComponent::WakeOnTagEdge(FGameplayTag Tag)
{
	if (bWakeIndexDirty)
	{
		RebuildWakeIndex();
	}
	if (!bHasTagWakes || bEndingPlay)
	{
		return;
	}
	for (const FWakeEntry& Entry : TagWakes)
	{
		// A published child satisfies a parent (requirements match the same way); a parent says nothing of a child.
		if (Tag.MatchesTag(Entry.Tag) && !Entry.Capability->bPendingRemoval)
		{
			Entry.Capability->WakeToDecide(CapabilitySystem ? CapabilitySystem->GetSoonestSerialFor(Entry.Capability) : 0);
		}
	}
}

void UCapabilityComponent::WakeOnInputEdge(FGameplayTag InputTag, uint64 EdgeSerial)
{
	if (bWakeIndexDirty)
	{
		RebuildWakeIndex();
	}
	if (!bHasInputWakes || bEndingPlay)
	{
		return;
	}
	for (const FWakeEntry& Entry : InputWakes)
	{
		if (Entry.Tag == InputTag && !Entry.Capability->bPendingRemoval)
		{
			Entry.Capability->WakeToDecide(EdgeSerial); // the frame WasActionStarted reports the edge
		}
	}
}

void UCapabilityComponent::WakeIfControlFlipped()
{
	const bool bControl = HasControl();
	if (bControl != bScheduleControl)
	{
		bScheduleControl = bControl;
		WakeAllCapabilities();
	}
}
