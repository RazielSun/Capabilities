// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Capabilities/CapabilityTypes.h"
#include "GameplayTagContainer.h"

/**
 * Blocker and active-tag claims of one capability component. Plain data (no UObject), unit-tested on its own.
 *
 * A claim is (tag, instigator); a tag counts while at least one live instigator claims it.
 * - Blocks match by hierarchy from the capability's side: a blocker on "Move" blocks a capability tagged "Move.Dash".
 *   Lookups walk the capability tag and its parents through a hash map, so their cost does not grow with the number
 *   of blockers. A capability's own claims never block it (FindMatchingBlocks is the one matcher every verdict uses).
 *   Generation() changes whenever a blocker claim is added or released, so callers can cache a verdict.
 * - Active tags are published exact; HasActiveTag("Move") is true while "Move.Dash" is published (parents are
 *   counted when a tag is published). ActiveGeneration() changes on every publish edge (a tag starts or stops being
 *   published), so a requirements verdict over the active tags can be cached the same way.
 */
struct CAPABILITIES_API FCapabilityTagClaims
{
	/** First claim made the tag active (true) or the last claim of an active tag went away (false). */
	using FActiveChanged = TFunctionRef<void(FGameplayTag Tag, bool bActive)>;

	bool IsEmpty() const { return Blocked.IsEmpty() && Active.IsEmpty(); }
	bool HasBlocks() const { return !Blocked.IsEmpty(); }
	uint32 Generation() const { return BlockGeneration; }
	/** Changes whenever a tag starts or stops being published (not when a second instigator claims a published tag). */
	uint32 ActiveGeneration() const { return ActiveTagGeneration; }

	void AddBlock(FGameplayTag Tag, UObject* Instigator);
	void RemoveBlock(FGameplayTag Tag, UObject* Instigator);
	/** True when a blocker is on this tag or one of its parents, whoever claims it. */
	bool IsTagBlocked(FGameplayTag CapabilityTag) const;
	/** Same for a tag set already expanded with its parents (see ExpandWithParents): one hash lookup per entry. */
	bool IsAnyBlocked(TConstArrayView<FGameplayTag> ExpandedTags) const { return FindMatchingBlocks(ExpandedTags, nullptr); }
	/**
	 * The blocker matcher. A blocker matches when its tag is in ExpandedTags (a capability's tags with their parents, see
	 * ExpandWithParents) and an instigator other than IgnoreInstigator claims it: a capability passes itself, so its own
	 * claims never block it. Returns true on a match; with OutMatches it collects every matching blocked tag, without it
	 * stops at the first.
	 */
	bool FindMatchingBlocks(TConstArrayView<FGameplayTag> ExpandedTags, const UObject* IgnoreInstigator,
		TArray<FGameplayTag>* OutMatches = nullptr) const;

	/** Returns true when the tag became active (first claim). */
	bool AddActive(FGameplayTag Tag, UObject* Instigator);
	/** Returns true when the tag stopped being active (last claim). */
	bool RemoveActive(FGameplayTag Tag, UObject* Instigator);
	/** True while the tag or one of its children is published. */
	bool HasActiveTag(FGameplayTag QueryTag) const;
	/** True while every tag of Tags is published, or a child of it (an empty set is always met). */
	bool HasAllActiveTags(const FGameplayTagContainer& Tags) const;
	/** True while any tag of Tags is published, or a child of it. */
	bool HasAnyActiveTag(const FGameplayTagContainer& Tags) const;
	/**
	 * The published tags as a container (with parents, as FGameplayTagQuery expects). Built on each call: only a tag
	 * query needs it, once per ActiveGeneration for a cached verdict. Not kept here, so the claims (and the component
	 * holding them) stay the size the schedule's hot path was laid out for.
	 */
	FGameplayTagContainer MakeActiveTagContainer() const;

	/** Drops claims whose instigator is gone; reports active tags that went away. Returns the number dropped. */
	int32 PruneStale(const TCHAR* OwnerName, TFunctionRef<void(FGameplayTag Tag)> OnActiveCleared);
	/** Drops every claim of one instigator (a capability being removed); logs each residual claim. */
	void RemoveAllBy(UObject* Instigator, const TCHAR* OwnerName, TFunctionRef<void(FGameplayTag Tag)> OnActiveCleared);
	void Reset();

	const TMap<FGameplayTag, FCapabilityTagEntry>& GetBlocked() const { return Blocked; }
	const TMap<FGameplayTag, FCapabilityTagEntry>& GetActive() const { return Active; }

	/** Tags plus all their parents, without duplicates (what IsAnyBlocked expects). */
	static void ExpandWithParents(const FGameplayTagContainer& Tags, TArray<FGameplayTag, TInlineAllocator<8>>& Out);

private:
	// First: the schedule reads the counters for every awake capability, next to its component's flags.
	uint32 BlockGeneration = 1;
	uint32 ActiveTagGeneration = 1;
	/** The claim holds the tag for someone else than IgnoreInstigator (a stale instigator counts until it is pruned). */
	static bool IsClaimedByOther(const FCapabilityTagEntry& Entry, const UObject* IgnoreInstigator);
	void OnActiveKey(FGameplayTag Tag, int32 Delta);
	/** Claimants bookkeeping: one more or one fewer claim (block or active) by Instigator. */
	void AddClaimant(const FCapabilityInstigator& Claim);
	void RemoveClaimant(const FCapabilityInstigator& Claim);
	/** Rebuilt from both maps after a slow prune. */
	void RebuildClaimants();

	TMap<FGameplayTag, FCapabilityTagEntry> Blocked;
	TMap<FGameplayTag, FCapabilityTagEntry> Active;
	/** Published tags and all their parents, counted per published tag (HasActiveTag in one lookup). */
	TMap<FGameplayTag, int32> ActiveWithParents;
	/**
	 * Every distinct instigator of a claim in either map, with its number of claims. PruneStale checks these (usually a
	 * handful) instead of walking every claim each frame, and walks the maps only when one of them is gone.
	 */
	struct FClaimant
	{
		TWeakObjectPtr<UObject> Instigator;
		int32 Claims = 0;
	};
	TArray<FClaimant, TInlineAllocator<4>> Claimants;
};
