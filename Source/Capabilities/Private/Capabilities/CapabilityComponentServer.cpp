// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
// UCapabilityComponent, server side of a client-controlled trail: receipt (stale check, admission), validation and
// relay. The rules themselves (order, time, sizes, rates, trust) are plain data in FCapabilityServerRelay; this file is
// the engine glue: RPCs, applying crumbs, undo notices, dormancy, logging.

#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityNetLog.h"
#include "Capabilities/CapabilityServerRelay.h"
#include "Capabilities/CapabilitySystem.h"
#include "Capabilities/CapabilityTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerState.h"

namespace CapabilityNetCVars
{
	// CapabilityComponentNet.cpp
	extern float ServerPlaybackDelay;
	extern int32 RelayBatchCrumbs;
}

/** The component's state as the server relay sees it (ICapabilityServerState). */
class FCapabilityComponentServerState final : public ICapabilityServerState
{
public:
	explicit FCapabilityComponentServerState(const UCapabilityComponent& InComponent) : Component(InComponent) {}

	virtual FCapability Describe(uint32 CapabilityId) const override
	{
		FCapability Out;
		if (const UBaseCapability* Capability = Component.FindCrumbCapability(CapabilityId))
		{
			Out.bFound = true;
			Out.bCrumb = Capability->GetNetMode() == ECapabilityNetMode::Crumb;
			Out.bActive = Capability->IsActive();
			Out.bAllowsObjectReferences = Capability->AllowsObjectReferencesInPayload();
			Out.bAllowsInactiveEvents = Capability->AllowsEventsWhileInactive();
		}
		return Out;
	}
	virtual int32 NumCrumbCapabilities() const override { return Component.CrumbTable.Num(); }
	virtual bool IsBlockedByServer(uint32 CapabilityId) const override
	{
		const UBaseCapability* Capability = Component.FindCrumbCapability(CapabilityId);
		return Capability && Component.IsBlockedByServerBlocks(*Capability);
	}
	virtual bool HasNetBlock(const FCapabilityNetBlock& Block) const override { return Component.ActiveNetBlocks.Contains(Block); }
	virtual int32 NumNetBlocks() const override { return Component.ActiveNetBlocks.Num(); }
	virtual bool IsServerKey(FName Key) const override { return Component.ServerBlockKeys.Contains(Key); }
	virtual bool IsServerBlockDesired(const FCapabilityNetBlock& Block) const override { return Component.ServerBlocksDesired.Contains(Block); }
	virtual bool ValidateCrumb(const FCapabilityCrumb& Crumb) const override
	{
		const UBaseCapability* Capability = Crumb.CapabilityId ? Component.FindCrumbCapability(Crumb.CapabilityId) : nullptr;
		return !Capability || Capability->ValidateCrumb(Crumb);
	}

private:
	const UCapabilityComponent& Component;
};

bool UCapabilityComponent::IsBlockedByServerBlocks(const UBaseCapability& Capability) const
{
	if (ServerBlocksDesired.IsEmpty())
	{
		return false;
	}
	const TArray<FGameplayTag, TInlineAllocator<8>>& Expanded = Capability.GetExpandedTags();
	for (const FCapabilityNetBlock& Block : ServerBlocksDesired)
	{
		if (Expanded.Contains(Block.Tag))
		{
			return true;
		}
	}
	return false;
}

void UCapabilityComponent::ServerCrumbs_Implementation(const FCapabilityCrumbBatch& Batch)
{
	// The RPC's parameter is ours until the call returns: decode and move from it instead of copying it.
	ReceiveBatch(const_cast<FCapabilityCrumbBatch&>(Batch), false);
}

void UCapabilityComponent::ServerAcceptCrumb(FCapabilityCrumb&& Crumb, FCapabilityCrumbBatch& Relay, const FCapabilityServerLimits& Limits)
{
	const FCapabilityCrumbDecision Decision = ServerRelay.Validate(Crumb, FCapabilityComponentServerState(*this), FPlatformTime::Seconds(), Limits);
	ServerRelay.NoteDecision(Crumb, Decision);
	if (Decision.Verdict == ECapabilityCrumbVerdict::Reject)
	{
		++NetStats.Rejected;
		LogCrumb(Decision.Reason, Crumb, Relay.Epoch);
		if (Decision.bUndo)
		{
			// The control side already applied it: tell it to undo, or it would diverge from everyone else for good.
			++NetStats.RejectNotices;
#if WITH_DEV_AUTOMATION_TESTS
			TestUndoNotices.Add(Crumb.Seq);
#endif
			ClientCrumbRejected(Relay.Epoch, Crumb.Seq, Crumb.Kind, Crumb.CapabilityId, Crumb.Tag, Crumb.Name);
		}
		return;
	}
	if (Decision.Verdict == ECapabilityCrumbVerdict::Ignore)
	{
		// Nothing changes here, so nothing changes for anyone else: not applied, not relayed (net_compare: not expected).
		++NetStats.Ignored;
		LogCrumb(TEXT("reject-idle"), Crumb, Relay.Epoch);
		return;
	}
	ServerRelay.LastRelayedSeq = Crumb.Seq;
	// Applied right away, so validating the next crumb sees this one's effect (an event after its activation).
	ApplyCrumb(Crumb);
	Relay.Crumbs.Add(MoveTemp(Crumb));
}

void UCapabilityComponent::SendRelay(FCapabilityCrumbBatch& Relay)
{
	if (Relay.Crumbs.IsEmpty() || !GetOwner())
	{
		return;
	}
	if (GetOwner()->NetDormancy > DORM_Awake)
	{
		GetOwner()->FlushNetDormancy();
	}
	RebuildServerSnapshot(); // see FlushOutgoing: a channel opened by this multicast gets the current snapshot
	const int32 Chunk = FMath::Clamp(CapabilityNetCVars::RelayBatchCrumbs, 1, 4096);
	NetStats.Relayed += Relay.Crumbs.Num();
	if (Relay.Crumbs.Num() <= Chunk)
	{
		EncodeWire(Relay);
		NoteWireBatch(Relay, true);
#if WITH_DEV_AUTOMATION_TESTS
		if (bTestRemoteControl)
		{
			TestRelays.Add(Relay);
		}
#endif
		MulticastCrumbs(Relay);
	}
	else
	{
		// Readers refuse batches above 4096 crumbs: a long jitter-buffer drain goes out in parts.
		uint32 PrevSeq = Relay.PrevSeq;
		for (int32 Start = 0; Start < Relay.Crumbs.Num(); Start += Chunk)
		{
			FCapabilityCrumbBatch Part;
			Part.Epoch = Relay.Epoch;
			Part.PrevSeq = PrevSeq;
			const int32 Count = FMath::Min(Chunk, Relay.Crumbs.Num() - Start);
			Part.Crumbs.Reserve(Count);
			for (int32 Index = Start; Index < Start + Count; ++Index)
			{
				Part.Crumbs.Add(MoveTemp(Relay.Crumbs[Index]));
			}
			PrevSeq = Part.Crumbs.Last().Seq;
			EncodeWire(Part);
			NoteWireBatch(Part, true);
#if WITH_DEV_AUTOMATION_TESTS
			if (bTestRemoteControl)
			{
				TestRelays.Add(Part);
			}
#endif
			MulticastCrumbs(Part);
		}
	}
	Relay.Crumbs.Reset();
	Relay.PrevSeq = ServerRelay.LastRelayedSeq;
}

void UCapabilityComponent::ReceiveOnServer(FCapabilityCrumbBatch& Batch)
{
	bool bFromControl = IsOwnerConnectionControl();
#if WITH_DEV_AUTOMATION_TESTS
	bFromControl |= bTestRemoteControl;
#endif
	if (Batch.Epoch != ControlState.Epoch || HasControl() || !bFromControl)
	{
		NetStats.DroppedStale += Batch.Crumbs.Num();
		for (const FCapabilityCrumb& Crumb : Batch.Crumbs)
		{
			// Sent by a previous control side after the server moved control: never relayed anywhere.
			LogCrumb(TEXT("reject-stale"), Crumb, Batch.Epoch);
		}
		return;
	}
	const FCapabilityServerLimits Limits = FCapabilityServerLimits::FromConsole(NetTrust);
	if (!FCapabilityServerRelay::AdmitBatchSize(Batch.Crumbs.Num(), Limits))
	{
		// An honest sender splits at MaxBatchCrumbs: nothing of an oversized batch is applied, relayed or answered.
		NetStats.Rejected += Batch.Crumbs.Num();
		CapabilityNetLog::LogNote(this, FString::Printf(TEXT("reject-batch crumbs=%d max=%d"), Batch.Crumbs.Num(), Limits.MaxBatchCrumbs));
		UE_LOG(LogCapabilities, Warning, TEXT("%s: client batch of %d crumbs dropped (limit %d)."), *GetNameSafe(GetOwner()), Batch.Crumbs.Num(), Limits.MaxBatchCrumbs);
		return;
	}
	// Receipt: seqs must grow, control times are clamped to the server's view of that clock (in place, so the relay and
	// every observer's playback see the same times).
	ServerRelay.AdmitBatch(Batch.Crumbs, GetControlTimeNow(), Limits, [this, &Batch](const FCapabilityCrumb& Crumb, bool bAdmitted) {
		++NetStats.Received;
		if (bAdmitted)
		{
			LogCrumb(TEXT("recv"), Crumb);
			return;
		}
		++NetStats.Rejected;
		LogCrumb(TEXT("reject-order"), Crumb, Batch.Epoch);
		if (FCapabilityServerRelay::NeedsUndoWhenRefused(Crumb))
		{
			++NetStats.RejectNotices;
#if WITH_DEV_AUTOMATION_TESTS
			TestUndoNotices.Add(Crumb.Seq);
#endif
			ClientCrumbRejected(Batch.Epoch, Crumb.Seq, Crumb.Kind, Crumb.CapabilityId, Crumb.Tag, Crumb.Name);
		}
	});
	if (Batch.Crumbs.IsEmpty())
	{
		return;
	}
	NoteControlTimeSample(Batch.Epoch, Batch.Crumbs.Last().ControlTime);
	const bool bDelayed = CapabilityNetCVars::ServerPlaybackDelay > 0.0f || !Playback.Queue.IsEmpty();
	FCapabilityCrumbBatch Relay;
	Relay.Epoch = Batch.Epoch;
	Relay.PrevSeq = ServerRelay.LastRelayedSeq;
	for (FCapabilityCrumb& Crumb : Batch.Crumbs)
	{
		if (bDelayed)
		{
			// Server jitter buffer: validated, applied and relayed when due (ApplyDueCrumbs), against the state of then.
			Playback.Queue.Push(MoveTemp(Crumb));
			continue;
		}
		ServerAcceptCrumb(MoveTemp(Crumb), Relay, Limits);
		if (bEndingPlay || !bNetworked || ControlState.Epoch != Batch.Epoch)
		{
			break; // user code destroyed the actor or moved control
		}
	}
	NetStats.MaxQueue = FMath::Max<uint32>(NetStats.MaxQueue, Playback.Queue.Num());
	SendRelay(Relay);
}

void UCapabilityComponent::KeepAwakeForClientControl()
{
	AActor* Owner = GetOwner();
	if (!Owner || Owner->NetDormancy <= DORM_Awake)
	{
		return;
	}
	if (!bForcedAwake)
	{
		DormancyBeforeClientControl = Owner->NetDormancy;
		bForcedAwake = true;
	}
	else
	{
		// Game code put the actor back to sleep while a client decides: its channel would close under the client.
		CapabilityNetLog::LogNote(this, FString::Printf(TEXT("dormancy-reawake dormancy=%d"), static_cast<int32>(Owner->NetDormancy)));
		DormancyBeforeClientControl = Owner->NetDormancy;
	}
	Owner->SetNetDormancy(DORM_Awake);
}

#if WITH_DEV_AUTOMATION_TESTS
void UCapabilityComponent::TestActAsServerFor(APlayerState* RemotePlayer)
{
	AActor* Owner = GetOwner();
	if (!bBeganPlay || bEndingPlay || !Owner || !Owner->HasAuthority())
	{
		return;
	}
	if (!bNetworked)
	{
		bNetworked = true;
		bTestRemoteControl = true;
		Snapshot.bValid = true;
		LastResolvedControl = FObjectKey(this); // never a control player: the first refresh starts epoch 1 either way
		if (CapabilitySystem)
		{
			CapabilitySystem->RegisterNetComponent(this);
		}
	}
	ControlPlayer = RemotePlayer;
	RefreshControl();
	Playback.Epoch = ControlState.Epoch;
}

void UCapabilityComponent::TestReceiveFromControlClient(const FCapabilityCrumbBatch& Batch)
{
	FCapabilityCrumbBatch Copy = Batch;
	ReceiveBatch(Copy, false);
}

TArray<FCapabilityCrumbBatch> UCapabilityComponent::TestTakeRelays()
{
	TArray<FCapabilityCrumbBatch> Out = MoveTemp(TestRelays);
	TestRelays.Reset();
	return Out;
}

TArray<uint32> UCapabilityComponent::TestTakeUndoNotices()
{
	TArray<uint32> Out = MoveTemp(TestUndoNotices);
	TestUndoNotices.Reset();
	return Out;
}
#endif
