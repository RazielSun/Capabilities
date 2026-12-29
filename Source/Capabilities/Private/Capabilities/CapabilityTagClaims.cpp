// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityTagClaims.h"

#include "GameplayTagsManager.h"

namespace
{
	/** Calls Visit for the tag and every parent, child to root, without allocating. */
	template <typename FVisit>
	bool VisitTagAndParents(FGameplayTag Tag, FVisit&& Visit)
	{
		if (!Tag.IsValid())
		{
			return false;
		}
		TSharedPtr<FGameplayTagNode> Node = UGameplayTagsManager::Get().FindTagNode(Tag);
		if (!Node.IsValid())
		{
			return Visit(Tag); // not registered (should not happen for valid tags): the tag itself only
		}
		for (const FGameplayTagNode* It = Node.Get(); It; It = It->GetParentTagNode().Get())
		{
			const FGameplayTag Current = It->GetCompleteTag();
			if (!Current.IsValid())
			{
				break; // the manager's root node
			}
			if (Visit(Current))
			{
				return true;
			}
		}
		return false;
	}
}

void FCapabilityTagClaims::ExpandWithParents(const FGameplayTagContainer& Tags, TArray<FGameplayTag, TInlineAllocator<8>>& Out)
{
	Out.Reset();
	for (const FGameplayTag& Tag : Tags)
	{
		VisitTagAndParents(Tag, [&Out](FGameplayTag Current) {
			Out.AddUnique(Current);
			return false;
		});
	}
}

void FCapabilityTagClaims::AddBlock(FGameplayTag Tag, UObject* Instigator)
{
	FCapabilityTagEntry& Entry = Blocked.FindOrAdd(Tag);
	const int32 Before = Entry.Instigators.Num();
	const FCapabilityInstigator Claim(Instigator);
	Entry.Instigators.AddUnique(Claim);
	if (Entry.Instigators.Num() != Before)
	{
		AddClaimant(Claim);
		// Who claims a tag is part of the verdict (own claims never block their owner): any new claimant changes it.
		++BlockGeneration;
	}
}

void FCapabilityTagClaims::RemoveBlock(FGameplayTag Tag, UObject* Instigator)
{
	if (FCapabilityTagEntry* Entry = Blocked.Find(Tag))
	{
		const FCapabilityInstigator Claim(Instigator);
		if (Entry->Instigators.Remove(Claim) == 0)
		{
			return;
		}
		RemoveClaimant(Claim);
		++BlockGeneration;
		if (Entry->Instigators.IsEmpty())
		{
			Blocked.Remove(Tag);
		}
	}
}

bool FCapabilityTagClaims::IsTagBlocked(FGameplayTag CapabilityTag) const
{
	if (Blocked.IsEmpty())
	{
		return false;
	}
	return VisitTagAndParents(CapabilityTag, [this](FGameplayTag Current) {
		const FCapabilityTagEntry* Entry = Blocked.Find(Current);
		return Entry && IsClaimedByOther(*Entry, nullptr);
	});
}

bool FCapabilityTagClaims::IsClaimedByOther(const FCapabilityTagEntry& Entry, const UObject* IgnoreInstigator)
{
	if (!IgnoreInstigator)
	{
		return !Entry.Instigators.IsEmpty();
	}
	for (const FCapabilityInstigator& Claim : Entry.Instigators)
	{
		if (Claim.Instigator.Get() != IgnoreInstigator)
		{
			return true;
		}
	}
	return false;
}

bool FCapabilityTagClaims::FindMatchingBlocks(TConstArrayView<FGameplayTag> ExpandedTags, const UObject* IgnoreInstigator,
	TArray<FGameplayTag>* OutMatches) const
{
	if (Blocked.IsEmpty())
	{
		return false;
	}
	bool bFound = false;
	for (const FGameplayTag& Tag : ExpandedTags)
	{
		const FCapabilityTagEntry* Entry = Blocked.Find(Tag);
		if (!Entry || !IsClaimedByOther(*Entry, IgnoreInstigator))
		{
			continue;
		}
		if (!OutMatches)
		{
			return true;
		}
		OutMatches->Add(Tag);
		bFound = true;
	}
	return bFound;
}

void FCapabilityTagClaims::OnActiveKey(FGameplayTag Tag, int32 Delta)
{
	++ActiveTagGeneration; // a publish edge: cached requirement verdicts are stale
	VisitTagAndParents(Tag, [this, Delta](FGameplayTag Current) {
		int32& Count = ActiveWithParents.FindOrAdd(Current);
		Count += Delta;
		if (Count <= 0)
		{
			ActiveWithParents.Remove(Current);
		}
		return false;
	});
}

bool FCapabilityTagClaims::AddActive(FGameplayTag Tag, UObject* Instigator)
{
	FCapabilityTagEntry& Entry = Active.FindOrAdd(Tag);
	const bool bBecameActive = Entry.Instigators.IsEmpty();
	const FCapabilityInstigator Claim(Instigator);
	const int32 Before = Entry.Instigators.Num();
	Entry.Instigators.AddUnique(Claim);
	if (Entry.Instigators.Num() != Before)
	{
		AddClaimant(Claim);
	}
	if (bBecameActive)
	{
		OnActiveKey(Tag, 1);
	}
	return bBecameActive;
}

bool FCapabilityTagClaims::RemoveActive(FGameplayTag Tag, UObject* Instigator)
{
	FCapabilityTagEntry* Entry = Active.Find(Tag);
	if (!Entry)
	{
		return false;
	}
	const FCapabilityInstigator Claim(Instigator);
	if (Entry->Instigators.Remove(Claim) > 0)
	{
		RemoveClaimant(Claim);
	}
	if (!Entry->Instigators.IsEmpty())
	{
		return false;
	}
	Active.Remove(Tag);
	OnActiveKey(Tag, -1);
	return true;
}

bool FCapabilityTagClaims::HasActiveTag(FGameplayTag QueryTag) const
{
	return QueryTag.IsValid() && ActiveWithParents.Contains(QueryTag);
}

bool FCapabilityTagClaims::HasAllActiveTags(const FGameplayTagContainer& Tags) const
{
	for (const FGameplayTag& Tag : Tags)
	{
		if (!HasActiveTag(Tag))
		{
			return false;
		}
	}
	return true;
}

bool FCapabilityTagClaims::HasAnyActiveTag(const FGameplayTagContainer& Tags) const
{
	if (ActiveWithParents.IsEmpty())
	{
		return false;
	}
	for (const FGameplayTag& Tag : Tags)
	{
		if (HasActiveTag(Tag))
		{
			return true;
		}
	}
	return false;
}

FGameplayTagContainer FCapabilityTagClaims::MakeActiveTagContainer() const
{
	FGameplayTagContainer Container;
	for (const TPair<FGameplayTag, FCapabilityTagEntry>& Pair : Active)
	{
		Container.AddTag(Pair.Key); // AddTag records the parents too
	}
	return Container;
}

void FCapabilityTagClaims::AddClaimant(const FCapabilityInstigator& Claim)
{
	for (FClaimant& Claimant : Claimants)
	{
		if (Claimant.Instigator == Claim.Instigator)
		{
			++Claimant.Claims;
			return;
		}
	}
	Claimants.Add({Claim.Instigator, 1});
}

void FCapabilityTagClaims::RemoveClaimant(const FCapabilityInstigator& Claim)
{
	for (int32 Index = 0; Index < Claimants.Num(); ++Index)
	{
		if (Claimants[Index].Instigator == Claim.Instigator)
		{
			if (--Claimants[Index].Claims <= 0)
			{
				Claimants.RemoveAtSwap(Index, EAllowShrinking::No);
			}
			return;
		}
	}
}

void FCapabilityTagClaims::RebuildClaimants()
{
	Claimants.Reset();
	for (const TMap<FGameplayTag, FCapabilityTagEntry>* Map : {&Blocked, &Active})
	{
		for (const TPair<FGameplayTag, FCapabilityTagEntry>& Pair : *Map)
		{
			for (const FCapabilityInstigator& Claim : Pair.Value.Instigators)
			{
				AddClaimant(Claim);
			}
		}
	}
}

int32 FCapabilityTagClaims::PruneStale(const TCHAR* OwnerName, TFunctionRef<void(FGameplayTag Tag)> OnActiveCleared)
{
	// Fast path, every frame: no claim can be stale while every distinct instigator is alive.
	bool bAllAlive = true;
	for (const FClaimant& Claimant : Claimants)
	{
		if (!Claimant.Instigator.IsValid())
		{
			bAllAlive = false;
			break;
		}
	}
	if (bAllAlive)
	{
		return 0;
	}
	int32 Dropped = 0;
	for (auto It = Blocked.CreateIterator(); It; ++It)
	{
		const int32 DroppedHere = It.Value().Instigators.RemoveAll([&](const FCapabilityInstigator& Claim) {
			if (Claim.Instigator.IsValid())
			{
				return false;
			}
			UE_LOG(LogCapabilities, Warning, TEXT("Pruned stale blocker claim from %s for %s on %s."), *Claim.InstigatorName.ToString(),
				*It.Key().ToString(), OwnerName);
			return true;
		});
		Dropped += DroppedHere;
		if (DroppedHere > 0)
		{
			++BlockGeneration;
		}
		if (It.Value().Instigators.IsEmpty())
		{
			It.RemoveCurrent();
		}
	}
	TArray<FGameplayTag, TInlineAllocator<4>> Cleared;
	for (auto It = Active.CreateIterator(); It; ++It)
	{
		Dropped += It.Value().Instigators.RemoveAll([&](const FCapabilityInstigator& Claim) {
			if (Claim.Instigator.IsValid())
			{
				return false;
			}
			UE_LOG(LogCapabilities, Warning, TEXT("Pruned stale active tag claim from %s for %s on %s."), *Claim.InstigatorName.ToString(),
				*It.Key().ToString(), OwnerName);
			return true;
		});
		if (It.Value().Instigators.IsEmpty())
		{
			Cleared.Add(It.Key());
			It.RemoveCurrent();
		}
	}
	for (const FGameplayTag& Tag : Cleared)
	{
		OnActiveKey(Tag, -1);
	}
	// Before the listeners: they may claim again, and those claims count through AddClaimant.
	RebuildClaimants();
	for (const FGameplayTag& Tag : Cleared)
	{
		// A listener of an earlier tag may have claimed this one again: its falling edge is stale then.
		if (!Active.Contains(Tag))
		{
			OnActiveCleared(Tag);
		}
	}
	return Dropped;
}

void FCapabilityTagClaims::RemoveAllBy(UObject* Instigator, const TCHAR* OwnerName, TFunctionRef<void(FGameplayTag Tag)> OnActiveCleared)
{
	if (!Instigator)
	{
		return;
	}
	const FCapabilityInstigator Claim(Instigator);
	for (auto It = Blocked.CreateIterator(); It; ++It)
	{
		if (It.Value().Instigators.Remove(Claim) > 0)
		{
			UE_LOG(LogCapabilities, Warning, TEXT("Capability %s left residual blocker claim for %s on %s."), *GetNameSafe(Instigator->GetClass()),
				*It.Key().ToString(), OwnerName);
			++BlockGeneration;
			if (It.Value().Instigators.IsEmpty())
			{
				It.RemoveCurrent();
			}
		}
	}
	Claimants.RemoveAllSwap([&Claim](const FClaimant& Claimant) { return Claimant.Instigator == Claim.Instigator; }, EAllowShrinking::No);
	TArray<FGameplayTag, TInlineAllocator<4>> Cleared;
	for (auto It = Active.CreateIterator(); It; ++It)
	{
		if (It.Value().Instigators.Remove(Claim) > 0)
		{
			UE_LOG(LogCapabilities, Warning, TEXT("Capability %s left residual active tag claim for %s on %s."), *GetNameSafe(Instigator->GetClass()),
				*It.Key().ToString(), OwnerName);
			if (It.Value().Instigators.IsEmpty())
			{
				Cleared.Add(It.Key());
				It.RemoveCurrent();
			}
		}
	}
	for (const FGameplayTag& Tag : Cleared)
	{
		OnActiveKey(Tag, -1);
	}
	for (const FGameplayTag& Tag : Cleared)
	{
		// A listener of an earlier tag may have claimed this one again: its falling edge is stale then.
		if (!Active.Contains(Tag))
		{
			OnActiveCleared(Tag);
		}
	}
}

void FCapabilityTagClaims::Reset()
{
	if (!Blocked.IsEmpty())
	{
		++BlockGeneration;
	}
	if (!Active.IsEmpty())
	{
		++ActiveTagGeneration;
	}
	Blocked.Reset();
	Active.Reset();
	ActiveWithParents.Reset();
	Claimants.Reset();
}
