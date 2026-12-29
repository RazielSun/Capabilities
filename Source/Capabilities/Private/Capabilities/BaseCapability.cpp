// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/BaseCapability.h"

#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityInputComponent.h"
#include "Capabilities/CapabilitySystem.h"
#include "Capabilities/CapabilityTagClaims.h"
#include "Capabilities/CapabilityTestHooks.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "InputActionValue.h"
#include "VisualLogger/VisualLogger.h"

DEFINE_LOG_CATEGORY(LogCapabilities);

ECapabilityPhase GetCapabilityPhase(ECapabilityTickGroup Group)
{
	if (Group <= ECapabilityTickGroup::ActionMovement)
	{
		return ECapabilityPhase::PrePhysics;
	}
	if (Group <= ECapabilityTickGroup::Gameplay)
	{
		return ECapabilityPhase::PostPhysics;
	}
	return ECapabilityPhase::LateUpdate;
}

void UBaseCapability::Initialize(AActor* InOwnerActor, UCapabilityComponent* InCapabilityComp)
{
	OwnerActor = InOwnerActor;
	CapabilityComp = InCapabilityComp;
	OnActivationRequirementsChanged();
}

void UBaseCapability::OnActivationRequirementsChanged()
{
	bHasRequirements = HasActivationRequirements();
	RequirementsCacheGeneration = 0;
	OnWakeSourcesChanged(); // a sleeper's requirement tags are wake sources
}

void UBaseCapability::OnWakeSourcesChanged()
{
	if (CapabilityComp)
	{
		CapabilityComp->bWakeIndexDirty = true;
	}
}

void UBaseCapability::Shutdown()
{
	DeactivationParams = FCapabilityDeactivationParams(); // never the previous deactivation's params
	SetCapabilityActive(false);
	OwnerActor = nullptr;
	CapabilityComp = nullptr;
}

bool UBaseCapability::CouldActivate() const
{
	// Blockers and requirements only: ShouldActivate belongs to the schedule (it may read per-frame state or consume input).
	return CapabilityComp && CapabilityComp->CanActivate(this) && MeetsActivationRequirements();
}

bool UBaseCapability::HasActivationRequirements() const
{
	return !ActivationRequiredTags.IsEmpty() || !ActivationBlockedTags.IsEmpty() || !ActivationQuery.IsEmpty();
}

bool UBaseCapability::MeetsActivationRequirements() const
{
	return !bHasRequirements || EvaluateActivationRequirements();
}

bool UBaseCapability::EvaluateActivationRequirements() const
{
	if (!CapabilityComp)
	{
		return false;
	}
	const FCapabilityTagClaims& Claims = CapabilityComp->GetClaims();
	if (RequirementsCacheGeneration != Claims.ActiveGeneration())
	{
		bRequirementsCache = Claims.HasAllActiveTags(ActivationRequiredTags) && !Claims.HasAnyActiveTag(ActivationBlockedTags)
			&& (ActivationQuery.IsEmpty() || ActivationQuery.Matches(Claims.MakeActiveTagContainer()));
		RequirementsCacheGeneration = Claims.ActiveGeneration();
	}
	return bRequirementsCache;
}

bool UBaseCapability::HasControl() const
{
	return !CapabilityComp || CapabilityComp->HasControl();
}

UCapabilitySystem* UBaseCapability::GetSystem() const
{
	if (UCapabilitySystem* System = CachedSystem.Get())
	{
		return System;
	}
	const UWorld* World = CapabilityComp ? CapabilityComp->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UCapabilitySystem>() : nullptr;
}

void UBaseCapability::RequestActivation()
{
	check(IsInGameThread());
	if (bActive || bPendingRemoval || !CapabilityComp)
	{
		return;
	}
	if (const UCapabilitySystem* System = GetSystem())
	{
		// Two slots: a request still due this frame or later keeps its frame, and a request for a later frame waits
		// beside it. One slot let a next-frame request overwrite a pending current one and starve it.
		// The soonest frame whose slot is still ahead (0.6.6): a request made before the slot in this frame is served in it.
		const uint64 Target = System->GetSoonestSerialFor(this);
		if (RequestedSerial >= System->GetFrameSerial() && RequestedSerial != 0 && RequestedSerial != Target)
		{
			FollowingRequestSerial = Target;
		}
		else
		{
			RequestedSerial = Target;
		}
	}
	WakeSlot();
}

void UBaseCapability::Wake()
{
	check(IsInGameThread());
	if (bPendingRemoval || !CapabilityComp)
	{
		return;
	}
	const UCapabilitySystem* System = GetSystem();
	WakeToDecide(System ? System->GetSoonestSerialFor(this) : 0);
}

void UBaseCapability::WakeToDecide(uint64 Serial)
{
	DecideSerial = FMath::Max(DecideSerial, Serial);
	WakeSlot();
}

void UBaseCapability::SetActivatesOnRequestOnly(bool bRequestOnly)
{
	if (bActivatesOnRequestOnly == bRequestOnly)
	{
		return;
	}
	bActivatesOnRequestOnly = bRequestOnly;
	if (!bRequestOnly)
	{
		Wake(); // polls from its soonest slot; turning it on needs nothing: the next slot reads the flag
	}
}

void UBaseCapability::SetSleepsUntilWoken(bool bSleeps)
{
	if (bSleepsUntilWoken == bSleeps)
	{
		return;
	}
	bSleepsUntilWoken = bSleeps;
	OnWakeSourcesChanged(); // its requirement tags join or leave the component's wake index
	if (!bSleeps)
	{
		Wake();
	}
}

bool UBaseCapability::HasPendingDecision(uint64 FrameSerial) const
{
	return FMath::Max3(RequestedSerial, FollowingRequestSerial, DecideSerial) > FrameSerial;
}

float UBaseCapability::GetDeactiveDuration() const
{
	if (!bSleeping && !bDozing)
	{
		return DeactiveDuration;
	}
	const UCapabilitySystem* System = GetSystem();
	const double Slept = System ? System->GetScheduleTime() - SleepStartTime : 0.0;
	return DeactiveDuration + static_cast<float>(Slept) * (OwnerActor ? OwnerActor->CustomTimeDilation : 1.0f);
}

void UBaseCapability::Sleep()
{
	UCapabilitySystem* System = GetSystem();
	if (bSleeping || !bScheduled || !System)
	{
		return; // a capability waiting for its first schedule slot runs once before it may sleep
	}
	bSleeping = true;
	if (!bDozing)
	{
		SleepStartTime = System->GetScheduleTime(); // a doze already started the idle clock
	}
	bDozing = false;
	System->SetScheduleSlotAwake(this, false);
}

void UBaseCapability::MaybeDoze(float DilatedDelta, uint64 FrameSerial)
{
	// Only a polled capability that decides here and is still inactive after its slot, with nothing due in a later frame
	// and no blocker of someone else on it (a held one keeps polling, so the release is seen in the frame polling sees it).
	if (bActive || bSleeping || bDozing || bPendingRemoval || bActivatesOnRequestOnly || !bScheduled || !CapabilityComp
		|| CapabilityComp->IsEndingPlay() || HasPendingDecision(FrameSerial) || !CapabilityComp->CanActivate(this))
	{
		return;
	}
	// Whole frames at this frame's delta: exact under fixed deltas, still about InactivePollInterval seconds at any rate.
	const float Frames = DilatedDelta > UE_SMALL_NUMBER ? FMath::Min(InactivePollInterval / DilatedDelta, 255.0f) : 255.0f;
	const int32 Stride = FMath::Clamp(FMath::RoundToInt(Frames), 1, 255);
	UCapabilitySystem* System = Stride > 1 ? GetSystem() : nullptr;
	if (!System)
	{
		return;
	}
	bDozing = true;
	SleepStartTime = System->GetScheduleTime(); // includes this frame, already in DeactiveDuration
	System->SetScheduleSlotMark(this, static_cast<uint8>(Stride));
}

void UBaseCapability::WakeSlot()
{
	if (!bSleeping && !bDozing)
	{
		return;
	}
	bSleeping = bDozing = false;
	if (UCapabilitySystem* System = GetSystem())
	{
		// The schedule time includes the current frame: its slot must not add that frame again (WakeSerial).
		DeactiveDuration += static_cast<float>(System->GetScheduleTime() - SleepStartTime) * (OwnerActor ? OwnerActor->CustomTimeDilation : 1.0f);
		WakeSerial = System->GetFrameSerial();
		System->SetScheduleSlotAwake(this, true);
	}
}

void UBaseCapability::MaybeSleep(EDecision Decision, bool bPolled)
{
	switch (Decision)
	{
	case EDecision::Skip:
	case EDecision::Replay:
		// Nothing to decide on this machine: woken by a replayed activation, a control change or going offline.
		Sleep();
		return;
	case EDecision::Decide:
		if (bActivatesOnRequestOnly || (bSleepsUntilWoken && bPolled && CapabilityComp->CanActivate(this)))
		{
			// A sleeper held by someone else's blocker keeps polling: it starts in the slot the release is seen, as polled.
			const UCapabilitySystem* System = GetSystem();
			if (!System || !HasPendingDecision(System->GetFrameSerial()))
			{
				Sleep(); // no request, decision frame or wake pending for a later frame
			}
		}
		return;
	}
}

const TArray<FGameplayTag, TInlineAllocator<8>>& UBaseCapability::GetExpandedTags() const
{
	if (ExpandedTagsSource != CapabilityTags.Num())
	{
		FCapabilityTagClaims::ExpandWithParents(CapabilityTags, ExpandedTags);
		ExpandedTagsSource = CapabilityTags.Num();
		BlockCacheGeneration = 0;
	}
	return ExpandedTags;
}

bool UBaseCapability::IsBlockedByClaims(const FCapabilityTagClaims& Claims) const
{
	GetExpandedTags();
	if (BlockCacheGeneration != Claims.Generation())
	{
		bBlockCache = Claims.FindMatchingBlocks(ExpandedTags, this);
		BlockCacheGeneration = Claims.Generation();
	}
	return bBlockCache;
}

bool UBaseCapability::WasActivationRequestedThisFrame() const
{
	check(IsInGameThread());
	if (!CapabilityComp || (RequestedSerial == 0 && FollowingRequestSerial == 0))
	{
		return false;
	}
	const UCapabilitySystem* System = GetSystem();
	return System && (RequestedSerial == System->GetFrameSerial() || FollowingRequestSerial == System->GetFrameSerial());
}

bool UBaseCapability::ShouldActivate() const { return false; }
bool UBaseCapability::ShouldDeactivate() const { return false; }
bool UBaseCapability::IsBlockedByOthers() const { return CapabilityComp && !CapabilityComp->CanActivate(this); }
bool UBaseCapability::IsBlockedNow() const { return IsBlockedByOthers(); }
void UBaseCapability::ResetForNewPlay()
{
	// Per-play bookkeeping only: authored settings stay. Shutdown already left it inactive and detached.
	RequestedSerial = FollowingRequestSerial = WakeSerial = DecideSerial = 0;
	ActiveDuration = DeactiveDuration = 0.0f;
	bActive = bPendingRemoval = bSleeping = bDozing = bScheduled = bQueuedForSchedule = false;
	CachedSystem.Reset();
	CachedInput.Reset();
	bInputLookedUp = false;
	ActivationSeq = 0;
	ScheduleBlock = ScheduleIndex = INDEX_NONE;
	SleepStartTime = 0.0;
	ExpandedTagsSource = -1;
	BlockCacheGeneration = 0;
	bBlockCache = false;
	RequirementsCacheGeneration = 0;
	bRequirementsCache = false;
	CrumbIndex = INDEX_NONE;
	// A new play registers again and appends after every capability already in the schedule.
	RegisterOrder = 0;
}

void UBaseCapability::OnActivated() {}
void UBaseCapability::TickActive(float DeltaTime) {}
void UBaseCapability::OnDeactivated() {}
void UBaseCapability::HandleInput(FGameplayTag InputTag, const FInputActionValue& Value) {}

UCapabilityInputComponent* UBaseCapability::GetCapabilityInput() const
{
	if (!bInputLookedUp && OwnerActor)
	{
		CachedInput = OwnerActor->FindComponentByClass<UCapabilityInputComponent>();
		bInputLookedUp = true;
	}
	return CachedInput.Get();
}

void UBaseCapability::CrumbEvent(FName EventName, const FInstancedStruct& Payload)
{
	check(IsInGameThread());
	if (!CapabilityComp || !CapabilityComp->IsNetworked())
	{
		OnCrumbEvent(EventName, Payload);
		return;
	}
	switch (NetMode)
	{
	case ECapabilityNetMode::Crumb:
		if (!HasControl())
		{
			return; // remote sides receive the event from the trail; a remote call is a no-op by design
		}
		CapabilityComp->EmitCrumb(ECapabilityCrumbKind::Event, this, EventName, FGameplayTag(), Payload);
		OnCrumbEvent(EventName, Payload);
		return;
	case ECapabilityNetMode::ControlOnly:
		if (HasControl())
		{
			OnCrumbEvent(EventName, Payload);
		}
		return;
	case ECapabilityNetMode::AuthorityOnly:
		if (OwnerActor && OwnerActor->HasAuthority())
		{
			OnCrumbEvent(EventName, Payload);
		}
		return;
	default:
		OnCrumbEvent(EventName, Payload);
		return;
	}
}

UBaseCapability::EDecision UBaseCapability::GetDecision() const
{
	if (!CapabilityComp || !CapabilityComp->IsNetworked())
	{
		return EDecision::Decide;
	}
	switch (NetMode)
	{
	case ECapabilityNetMode::ControlOnly:
		return CapabilityComp->HasControl() ? EDecision::Decide : EDecision::Skip;
	case ECapabilityNetMode::AuthorityOnly:
		return OwnerActor && OwnerActor->HasAuthority() ? EDecision::Decide : EDecision::Skip;
	case ECapabilityNetMode::Crumb:
		return CapabilityComp->HasControl() ? EDecision::Decide : EDecision::Replay;
	default:
		return EDecision::Decide;
	}
}

void UBaseCapability::SetCapabilityActive(bool bNewActive)
{
	if (bActive == bNewActive)
	{
		return;
	}

	bActive = bNewActive;
	if (bActive)
	{
		WakeSlot(); // replayed activations, snapshots and decisions alike: an active capability always ticks
		ActiveDuration = 0.0f;
		UE_VLOG(OwnerActor, LogCapabilities, Verbose, TEXT("Activated %s%s"), *GetClass()->GetName(), ActivationParams.bReplayed ? TEXT(" (replayed)") : TEXT(""));
		OnActivated();
	}
	else
	{
		DeactiveDuration = 0.0f;
		UE_VLOG(OwnerActor, LogCapabilities, Verbose, TEXT("Deactivated %s%s"), *GetClass()->GetName(), DeactivationParams.bReplayed ? TEXT(" (replayed)") : TEXT(""));
		OnDeactivated();
	}
}

void UBaseCapability::ActivateFromDecision()
{
	FCapabilityActivationParams Params;
	Params.ControlTime = CapabilityComp->GetControlTimeNow();
	PreActivation(Params);
	ActivationParams = MoveTemp(Params);
	ActivationSeq = 0;
	if (NetMode == ECapabilityNetMode::Crumb && CapabilityComp->IsNetworked())
	{
		// Emit first so events raised inside OnActivated follow the activation in the trail.
		ActivationSeq = CapabilityComp->EmitCrumb(ECapabilityCrumbKind::Activate, this, NAME_None, FGameplayTag(), ActivationParams.Payload);
	}
	SetCapabilityActive(true);
}

void UBaseCapability::DeactivateFromDecision(bool bBlocked, bool bRequirementsLost)
{
	FCapabilityDeactivationParams Params;
	Params.ControlTime = CapabilityComp->GetControlTimeNow();
	Params.bBlocked = bBlocked;
	Params.bRequirementsLost = bRequirementsLost;
	PreDeactivation(Params);
	DeactivationParams = MoveTemp(Params);
	if (NetMode == ECapabilityNetMode::Crumb && CapabilityComp->IsNetworked())
	{
		CapabilityComp->EmitCrumb(ECapabilityCrumbKind::Deactivate, this, NAME_None, FGameplayTag(), DeactivationParams.Payload);
	}
	SetCapabilityActive(false);
}

void UBaseCapability::ApplyReplayedActivation(const FCapabilityCrumb& Crumb)
{
	if (bActive || bPendingRemoval)
	{
		return;
	}
	ActivationParams.Payload = Crumb.Payload;
	ActivationParams.ControlTime = Crumb.ControlTime;
	ActivationParams.bReplayed = true;
	SetCapabilityActive(true);
}

void UBaseCapability::ApplyReplayedDeactivation(const FCapabilityCrumb& Crumb)
{
	if (!bActive)
	{
		return;
	}
	DeactivationParams.Payload = Crumb.Payload;
	DeactivationParams.ControlTime = Crumb.ControlTime;
	DeactivationParams.bReplayed = true;
	DeactivationParams.bBlocked = false;
	DeactivationParams.bRequirementsLost = false;
	DeactivationParams.bRejected = false;
	SetCapabilityActive(false);
}

void UBaseCapability::ApplyRejectedActivation()
{
	if (!bActive)
	{
		return;
	}
	DeactivationParams = FCapabilityDeactivationParams();
	DeactivationParams.ControlTime = CapabilityComp ? CapabilityComp->GetControlTimeNow() : 0.0;
	DeactivationParams.bRejected = true;
	UE_VLOG(OwnerActor, LogCapabilities, Log, TEXT("Activation of %s rejected by the server"), *GetClass()->GetName());
	SetCapabilityActive(false);
}

void UBaseCapability::UpdateCapability(float DeltaTime, uint64 FrameSerial)
{
	if (bPendingRemoval || !CapabilityComp || CapabilityComp->IsEndingPlay())
	{
		return;
	}

	const EDecision Decision = GetDecision();
	if (Decision == EDecision::Skip)
	{
		// Control or authority moved away from this machine: stop locally, nothing to sync.
		if (bActive) DeactivationParams = FCapabilityDeactivationParams(); // never the previous deactivation's params
		SetCapabilityActive(false);
		MaybeSleep(Decision, false);
		return;
	}

	const float Dilated = DeltaTime * (OwnerActor ? OwnerActor->CustomTimeDilation : 1.0f);
	bool bPoll = false;
	// Test hook: crumb capabilities stop deciding so every process converges before the state dump.
	if (Decision == EDecision::Decide && !(NetMode == ECapabilityNetMode::Crumb && CapabilityTestHooks::IsQuiescing()))
	{
		bPoll = !bActive;
		if (bPoll && bActivatesOnRequestOnly && !WasActivationRequestedThisFrame() && DecideSerial != FrameSerial)
		{
			// Woken for another reason (control change, offline, first frame): no request or wake source, no decision.
			bPoll = false;
		}
		// InactivePollInterval needs no test here: a dozing capability runs only on its poll frames and when woken (0.6.7).
		// Requirements are evaluated exactly where ShouldActivate would be: a request-only capability in its request's
		// frame, a polled one on its poll frames. A request whose requirements are unmet expires, like a blocked one.
		if (bPoll && CapabilityComp->CanActivate(this) && (!bHasRequirements || EvaluateActivationRequirements()) && ShouldActivate())
		{
			ActivateFromDecision();
		}
		if (bPendingRemoval)
		{
			return;
		}
		if (bActive)
		{
			const bool bBlocked = bDeactivateWhenBlocked && IsBlockedNow();
			const bool bRequirementsLost = !bBlocked && bHasRequirements && bDeactivateWhenRequirementsLost && !EvaluateActivationRequirements();
			if (bBlocked || bRequirementsLost || ShouldDeactivate())
			{
				DeactivateFromDecision(bBlocked, bRequirementsLost);
			}
		}
		if (bPendingRemoval)
		{
			return;
		}
	}

	if (bActive)
	{
		ActiveDuration += Dilated;
		TickActive(Dilated);
		return;
	}
	if (WakeSerial != FrameSerial)
	{
		DeactiveDuration += Dilated;
	}
	if ((Decision != EDecision::Decide || bActivatesOnRequestOnly || bSleepsUntilWoken) && !bPendingRemoval && CapabilityComp
		&& !CapabilityComp->IsEndingPlay())
	{
		MaybeSleep(Decision, bPoll);
	}
	if (InactivePollInterval > 0.0f && Decision == EDecision::Decide)
	{
		MaybeDoze(Dilated, FrameSerial);
	}
}
