// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Capabilities/CapabilityTypes.h"
#include "GameplayTagContainer.h"
#include "UObject/Object.h"

#include "BaseCapability.generated.h"

class AActor;
class UCapabilityComponent;
class UCapabilityInputComponent;
class UCapabilitySystem;
struct FCapabilityTagClaims;
struct FInputActionValue;

UCLASS(Abstract, BlueprintType, EditInlineNew, DefaultToInstanced)
class CAPABILITIES_API UBaseCapability : public UObject
{
	GENERATED_BODY()

public:
	bool IsActive() const { return bActive; }
	bool IsPendingRemoval() const { return bPendingRemoval; }
	/**
	 * No blocker vetoes an activation now and the activation requirements are met (ShouldActivate belongs to the
	 * schedule and is not called).
	 */
	bool CouldActivate() const;
	/**
	 * The requirements layer: every ActivationRequiredTags tag is published on this capability's component, no
	 * ActivationBlockedTags tag is, and ActivationQuery (when set) matches the published tags. A parent tag is met by a
	 * published child. Always true without requirements; cached until a tag starts or stops being published.
	 */
	bool MeetsActivationRequirements() const;
	/** Any of ActivationRequiredTags, ActivationBlockedTags or ActivationQuery is set. */
	bool HasActivationRequirements() const;
	const FGameplayTagContainer& GetActivationRequiredTags() const { return ActivationRequiredTags; }
	const FGameplayTagContainer& GetActivationBlockedTags() const { return ActivationBlockedTags; }
	const FGameplayTagQuery& GetActivationQuery() const { return ActivationQuery; }
	bool DeactivatesWhenRequirementsLost() const { return bDeactivateWhenRequirementsLost; }
	/**
	 * True when a blocker claimed by anything but this capability matches one of its tags or their parents. A
	 * capability's own claims never block it: a dash that blocks "Movement" while tagged "Movement.Dash" still sees a
	 * stun's block. The same verdict gates activation, bDeactivateWhenBlocked, IsBlockedNow and routed input.
	 */
	bool IsBlockedByOthers() const;
	float GetActiveDuration() const { return ActiveDuration; }
	/** Time since deactivation (dilated by the owner's CustomTimeDilation); also advances while the capability sleeps. */
	float GetDeactiveDuration() const;
	/** Skipped by the schedule until something wakes it (see bActivatesOnRequestOnly and bSleepsUntilWoken). */
	bool IsSleeping() const { return bSleeping; }
	/**
	 * Between two poll frames of InactivePollInterval (0.6.7): the schedule skips it without touching the object except
	 * on its poll frames; anything that would wake a sleeper ends the doze at once.
	 */
	bool IsDozing() const { return bDozing; }
	bool ActivatesOnRequestOnly() const { return bActivatesOnRequestOnly; }
	bool SleepsUntilWoken() const { return bSleepsUntilWoken; }
	/**
	 * Runtime switch of bActivatesOnRequestOnly, which the capability's slot reads every frame. On: from its next slot it
	 * decides only in a request's frame and sleeps when none is due. Off: it is woken (Wake) and polls from its soonest slot.
	 */
	void SetActivatesOnRequestOnly(bool bRequestOnly);
	/**
	 * Runtime switch of bSleepsUntilWoken, read the same way. On: it sleeps after its next unblocked poll that does not
	 * activate it. Off: it is woken and polls every frame again.
	 */
	void SetSleepsUntilWoken(bool bSleeps);
	/**
	 * Puts the capability back on the schedule to decide in its soonest slot (this frame if its slot has not run yet, else
	 * the next one), as a capability that never sleeps would: ShouldActivate runs there, also for a request-only capability.
	 * It is not a request (WasActivationRequestedThisFrame stays false), and an active or awake capability is not changed
	 * except that it will not fall asleep before that slot. For state outside the declared wake sources: an attribute, a
	 * flag of another component, a timer.
	 */
	void Wake();
	/**
	 * Wake sources (0.6.6): published tags of this capability's component whose edges (the first claim, the last release;
	 * a published child of a listed tag counts) make it decide in its soonest slot, the frame a polled capability would
	 * see the change. For a request-only capability that is one decision frame (an edge, not a level: a tag still
	 * published when it next becomes inactive is not looked at again); for bSleepsUntilWoken the capability then polls
	 * until it falls asleep again. Asked when the component builds its wake index (after Initialize, after every
	 * composition change and after OnWakeSourcesChanged); a virtual, so declaring sources costs no memory per instance.
	 */
	virtual void GetWakeTags(FGameplayTagContainer& OutTags) const {}
	/**
	 * Wake sources (0.6.6): input tags whose Started edge (UCapabilityInputComponent::RecordStarted, exact tag) makes the
	 * capability decide in the frame the edge is stamped for, the frame WasActionStarted reports it, as polling would;
	 * also while it is active, for a capability that ends before that frame. Not a request (WasActivationRequestedThisFrame
	 * stays false). Held input is no edge: a request-only capability blocked at the press does not start when the block
	 * goes while the button is still held (use bSleepsUntilWoken, which keeps polling while blocked, or poll).
	 */
	virtual void GetWakeInputTags(FGameplayTagContainer& OutInputTags) const {}
	ECapabilityTickGroup GetTickGroup() const { return TickGroup; }
	int32 GetTickGroupOrder() const { return TickGroupOrder; }
	uint64 GetRegisterOrder() const { return RegisterOrder; }
	const FGameplayTagContainer& GetCapabilityTags() const { return CapabilityTags; }
	FName GetDebugCategory() const { return DebugCategory; }
	AActor* GetOwnerActor() const { return OwnerActor; }
	UCapabilityComponent* GetCapabilityComponent() const { return CapabilityComp; }
	void RequestActivation();
	bool WasActivationRequestedThisFrame() const;

	ECapabilityNetMode GetNetMode() const { return NetMode; }
	/** Stable id shared by every machine (CRC of the class path). */
	uint32 GetNetId() const { return NetId; }
	/** True on the machine that decides for this actor (always true offline). */
	bool HasControl() const;
	bool DeactivatesWhenBlocked() const { return bDeactivateWhenBlocked; }
	const FCapabilityActivationParams& GetActivationParams() const { return ActivationParams; }
	const FCapabilityDeactivationParams& GetDeactivationParams() const { return DeactivationParams; }

	/**
	 * Server-side plausibility check for an activation or event coming from a remote control side. Reject = not
	 * relayed; a rejected activation is undone on the control side (OnDeactivated with bRejected). Deactivations are
	 * never validated: stopping cannot be refused.
	 */
	virtual bool ValidateCrumb(const FCapabilityCrumb& Crumb) const { return true; }
	/** Payload structs holding object references are rejected by the server unless this is set. */
	bool AllowsObjectReferencesInPayload() const { return bAllowObjectReferencesInPayload; }
	/** Validated trust: the server accepts this capability's crumb events while it is inactive there. */
	bool AllowsEventsWhileInactive() const { return bAllowEventsWhileInactive; }

protected:
	virtual void Initialize(AActor* InOwnerActor, UCapabilityComponent* InCapabilityComp);
	virtual void Shutdown();
	/** Called only where this capability may decide (see ECapabilityNetMode). */
	virtual bool ShouldActivate() const;
	virtual bool ShouldDeactivate() const;
	/** Control side, right after ShouldActivate returned true: fill what remote sides need (direction, combo index). */
	virtual void PreActivation(FCapabilityActivationParams& Params) const {}
	virtual void PreDeactivation(FCapabilityDeactivationParams& Params) const {}
	/**
	 * Same as IsBlockedByOthers(): a blocker claimed by someone else matches one of this capability's tags.
	 * With bDeactivateWhenBlocked the deciding side deactivates on its own; otherwise blockers only gate activation.
	 */
	bool IsBlockedNow() const;
	/**
	 * Requirements are read when the capability is initialized; call this after changing ActivationRequiredTags,
	 * ActivationBlockedTags or ActivationQuery at runtime (it also drops the cached verdict).
	 */
	void OnActivationRequirementsChanged();
	/** Call after what GetWakeTags or GetWakeInputTags return changed: the component rebuilds its wake index. */
	void OnWakeSourcesChanged();
	/** Runs on every side that sees the activation; read GetActivationParams() for the control side's payload. */
	virtual void OnActivated();
	virtual void TickActive(float DeltaTime);
	virtual void OnDeactivated();
	/** Same-frame semantic input hook. Binding remains owned by the Character. */
	virtual void HandleInput(FGameplayTag InputTag, const FInputActionValue& Value);
	UCapabilityInputComponent* GetCapabilityInput() const;

	/**
	 * Crumb capabilities, control side: run OnCrumbEvent here now and on every other side at the same point of the
	 * trail (a call on a remote side is ignored). Other net modes run OnCrumbEvent only where the capability decides
	 * (Local: here; ControlOnly: control side; AuthorityOnly: server). Offline it simply calls OnCrumbEvent.
	 */
	void CrumbEvent(FName EventName, const FInstancedStruct& Payload = FInstancedStruct());
	virtual void OnCrumbEvent(FName EventName, const FInstancedStruct& Payload) {}

	// Layout (0.6.4): what the schedule reads for an awake capability comes first and fits in the first three cache lines
	// of the object (UObject header, then CapabilityTags, the hot fields and the hot config); everything else follows.
	// Declaration order only: names, access and defaults are unchanged. See docs/proofs/2026-12-29-linux-0.6.4.

	UPROPERTY(EditDefaultsOnly, Category = "Capability")
	FGameplayTagContainer CapabilityTags;

private:
	UPROPERTY(Transient)
	TObjectPtr<UCapabilityComponent> CapabilityComp;

	UPROPERTY(Transient)
	TObjectPtr<AActor> OwnerActor;

	uint64 RequestedSerial = 0;
	/** A request for a later frame made while RequestedSerial was still due (two pending frames at most). */
	uint64 FollowingRequestSerial = 0;
	/** Frame serial of the last wake: that frame's delta is already in DeactiveDuration. */
	uint64 WakeSerial = 0;
	float ActiveDuration = 0.0f;
	float DeactiveDuration = 0.0f;
	/** Between poll frames of InactivePollInterval (0.6.7; in the bytes of 0.6.6's float countdown, so no offset moved). */
	bool bDozing = false;

protected:
	/**
	 * While inactive, evaluate ShouldActivate only every this many seconds (0 = every frame). Since 0.6.7 the interval is
	 * a whole number of capability frames: after a poll that did not activate it, the capability dozes for
	 * round(InactivePollInterval / the frame's dilated delta) frames (2 to 255; 1 or less polls every frame) and polls on
	 * the frames its component's phase selects, so actors spawned together poll on different frames. The schedule skips
	 * it untouched in between. Requests, Wake(), wake sources, activation and control changes end the doze at once (the
	 * soonest slot, as without an interval); a capability held by someone else's blocker does not doze, so a released
	 * block is seen in the frame polling sees it. Active capabilities never doze.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Capability", meta = (ClampMin = "0"))
	float InactivePollInterval = 0.0f;

private:
	// Blocker and requirements caches: the verdicts for one claims generation (see IsBlockedByClaims).
	mutable int32 ExpandedTagsSource = -1;
	mutable uint32 BlockCacheGeneration = 0;
	mutable uint32 RequirementsCacheGeneration = 0;

protected:
	UPROPERTY(EditDefaultsOnly, Category = "Capability|Network")
	ECapabilityNetMode NetMode = ECapabilityNetMode::Local;

	/** Deciding side deactivates this capability while a blocker of someone else matches it (its own never do). */
	UPROPERTY(EditDefaultsOnly, Category = "Capability")
	bool bDeactivateWhenBlocked = false;

	/**
	 * While inactive, the capability sleeps: the schedule skips it until RequestActivation() (or input routed to
	 * HandleInput that calls it) wakes it, and ShouldActivate runs only in the frame the request targets (the core never
	 * calls it in any other frame, whatever woke the capability). For abilities, actions and emotes that never start on
	 * their own. An idle capability then costs nothing per frame.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Capability")
	bool bActivatesOnRequestOnly = false;

	/**
	 * The deciding side deactivates an active capability in the first capability frame its requirements are not met,
	 * before ShouldDeactivate. Off by default: requirements then only gate activation, like blockers.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Capability|Requirements")
	bool bDeactivateWhenRequirementsLost = false;

	/**
	 * While inactive, the capability sleeps between the events that can change its ShouldActivate verdict and polls as
	 * usual in every slot it is awake for (0.6.6). It falls asleep after a slot in which it was asked (blockers,
	 * requirements, ShouldActivate) and did not activate, unless a blocker of someone else holds it (then it keeps polling,
	 * so a released block is seen in the same slot polling would see it). It wakes on an edge of GetWakeTags or of its
	 * requirement tags (ActivationRequiredTags, ActivationBlockedTags, the tags of ActivationQuery), on a Started edge of
	 * GetWakeInputTags, on RequestActivation and on Wake(); a wake lands in the soonest slot, the frame a polled capability
	 * would see the change. Exactly like polling only when ShouldActivate reads nothing else; bActivatesOnRequestOnly wins
	 * when both are set.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Capability|Sleep")
	bool bSleepsUntilWoken = false;

private:
	bool bActive = false;
	bool bPendingRemoval = false;
	bool bSleeping = false;
	bool bScheduled = false;
	bool bQueuedForSchedule = false;
	/** HasActivationRequirements() as of Initialize / OnActivationRequirementsChanged: the schedule's fast path. */
	bool bHasRequirements = false;
	mutable bool bBlockCache = false;
	mutable bool bRequirementsCache = false;

	// Cold from here on.
protected:
	/** Free-form grouping label shown and filtered by the capability debug surface. */
	UPROPERTY(EditDefaultsOnly, Category = "Capability")
	FName DebugCategory;

	UPROPERTY(EditDefaultsOnly, Category = "Capability")
	ECapabilityTickGroup TickGroup = ECapabilityTickGroup::Gameplay;

	UPROPERTY(EditDefaultsOnly, Category = "Capability")
	int32 TickGroupOrder = 0;

	/**
	 * Allow payload structs with object references from a client control side. They resolve to whatever object the
	 * client names, so validate them in ValidateCrumb.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Capability|Network")
	bool bAllowObjectReferencesInPayload = false;

	/**
	 * Crumb capabilities under Validated trust: the server refuses crumb events of a capability that is not active there
	 * (an event raised from OnDeactivated or HandleInput while idle). Set this when such events are part of the design.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Capability|Network")
	bool bAllowEventsWhileInactive = false;

	/**
	 * Requirements (pull): tags this capability needs published on its own component before ShouldActivate is asked.
	 * A required parent is met by a published child ("State.Movement" by "State.Movement.Dashing").
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Capability|Requirements")
	FGameplayTagContainer ActivationRequiredTags;

	/** Requirements (pull): no tag of these, nor a child of one, may be published for an activation. */
	UPROPERTY(EditDefaultsOnly, Category = "Capability|Requirements")
	FGameplayTagContainer ActivationBlockedTags;

	/** Requirements (pull): when set, must match the published tags (with their parents), e.g. "A and not B". */
	UPROPERTY(EditDefaultsOnly, Category = "Capability|Requirements")
	FGameplayTagQuery ActivationQuery;

private:
	enum class EDecision : uint8 { Decide, Replay, Skip };
	EDecision GetDecision() const;
	/** FrameSerial: the system's current frame (passed in so the hot path never resolves the weak system pointer). */
	void UpdateCapability(float DeltaTime, uint64 FrameSerial);
	void SetCapabilityActive(bool bNewActive);
	void ActivateFromDecision();
	void DeactivateFromDecision(bool bBlocked, bool bRequirementsLost = false);
	/** The cached verdict behind MeetsActivationRequirements; out of line so the schedule's hot path stays small. */
	FORCENOINLINE bool EvaluateActivationRequirements() const;
	void ApplyReplayedActivation(const FCapabilityCrumb& Crumb);
	void ApplyReplayedDeactivation(const FCapabilityCrumb& Crumb);
	/** Control side: the server refused this activation; deactivate locally without a crumb. */
	void ApplyRejectedActivation();
	UCapabilitySystem* GetSystem() const;
	/** Inactive and nothing to decide here this frame: leave the schedule until woken (bPolled: it was asked this frame). */
	void MaybeSleep(EDecision Decision, bool bPolled);
	void Sleep();
	/** InactivePollInterval: after a poll that did not activate it, skip the frames until its next poll frame (0.6.7). */
	FORCENOINLINE void MaybeDoze(float DilatedDelta, uint64 FrameSerial);
	/** Back on the schedule every frame, nothing more (activation, requests, control changes; ends a sleep or a doze). */
	void WakeSlot();
	/** A wake source: decide in the slot of frame Serial (and stay awake until then), then wake the slot. */
	void WakeToDecide(uint64 Serial);
	/** A request, a decision frame or a wake is due in a later frame than FrameSerial. */
	bool HasPendingDecision(uint64 FrameSerial) const;
	/** Blocker verdict against the owning component's claims (own claims ignored), cached per claims generation. */
	bool IsBlockedByClaims(const FCapabilityTagClaims& Claims) const;
	/** CapabilityTags with all their parents (rebuilt when the tag count changes). */
	const TArray<FGameplayTag, TInlineAllocator<8>>& GetExpandedTags() const;

	UPROPERTY(Transient)
	FCapabilityActivationParams ActivationParams;

	UPROPERTY(Transient)
	FCapabilityDeactivationParams DeactivationParams;

	TWeakObjectPtr<UCapabilitySystem> CachedSystem;
	mutable TWeakObjectPtr<UCapabilityInputComponent> CachedInput;
	mutable bool bInputLookedUp = false;

	uint64 RegisterOrder = 0;
	uint32 NetId = 0;
	/** Control side: seq of the crumb that activated this capability (matched against server rejections). */
	uint32 ActivationSeq = 0;
	/** Place in the system's schedule: block and slot (stable until the block compacts). */
	int32 ScheduleBlock = INDEX_NONE;
	int32 ScheduleIndex = INDEX_NONE;
	double SleepStartTime = 0.0;
	/** The latest frame a wake source asked this capability to decide in (0.6.6; see Wake and GetWakeInputTags). */
	uint64 DecideSerial = 0;

	/** CapabilityTags with all their parents (the blocker matcher's input, rebuilt when the tag count changes). */
	mutable TArray<FGameplayTag, TInlineAllocator<8>> ExpandedTags;

	/** Index among the component's crumb capabilities (wire id); INDEX_NONE for other net modes. */
	int32 CrumbIndex = INDEX_NONE;

	/** Clears per-play state when its component begins play again after EndPlay (a streamed level shown again). */
	void ResetForNewPlay();

	friend class UCapabilityComponent;
	friend class UCapabilitySystem;
};
