// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
// UCapabilityComponent, network half: control and epochs, the crumb trail (send, receive, play back), network blocks,
// the snapshot, deferred owner actions. The server's reception of a client control side (admission, validation,
// relay) is in CapabilityComponentServer.cpp, its rules in FCapabilityServerRelay; the local half (composition,
// claims, lifecycle) is in CapabilityComponent.cpp.

#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityNetLog.h"
#include "Capabilities/CapabilitySystem.h"
#include "Capabilities/CapabilityTestHooks.h"
#include "Capabilities/CapabilityTypes.h"
PRAGMA_DISABLE_DEPRECATION_WARNINGS // 5.7: ActorChannel.h overrides a deprecated UChannel method
#include "Engine/ActorChannel.h"
PRAGMA_ENABLE_DEPRECATION_WARNINGS
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "InputActionValue.h"
#include "Misc/Crc.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ObjectKey.h"

namespace CapabilityNetCVars
{
	float PlaybackDelay = 0.1f;
	float ServerPlaybackDelay = 0.0f;
	float MinFlushInterval = 1.0f / 60.0f;
	float MaxHold = 1.0f;
	int32 MaxHeldCrumbs = 1024;
	int32 RelayBatchCrumbs = 1024;

	FAutoConsoleVariableRef CVarPlaybackDelay(TEXT("capabilities.Net.PlaybackDelay"), PlaybackDelay,
		TEXT("Seconds a remote client plays crumbs behind the control side (jitter buffer)."));
	FAutoConsoleVariableRef CVarServerPlaybackDelay(TEXT("capabilities.Net.ServerPlaybackDelay"), ServerPlaybackDelay,
		TEXT("Seconds the server plays client-controlled crumbs behind the client (0 = as soon as received)."));
	FAutoConsoleVariableRef CVarMinFlushInterval(TEXT("capabilities.Net.MinFlushInterval"), MinFlushInterval,
		TEXT("Minimum seconds between two crumb batches of one actor (0 = every frame); keeps reliable RPCs at a net rate."));
	FAutoConsoleVariableRef CVarMaxHold(TEXT("capabilities.Net.MaxHold"), MaxHold,
		TEXT("Longest a received crumb waits in the jitter buffer: one stamped further ahead of the clock estimate is played at once."));
	FAutoConsoleVariableRef CVarMaxHeldCrumbs(TEXT("capabilities.Net.MaxHeldCrumbs"), MaxHeldCrumbs,
		TEXT("Control client: crumbs held while the actor has no channel before they are dropped (the full state is published again when the channel is back)."));
	FAutoConsoleVariableRef CVarRelayBatchCrumbs(TEXT("capabilities.Net.RelayBatchCrumbs"), RelayBatchCrumbs,
		TEXT("Crumbs per relay batch from the server (larger relays are split; readers refuse more than 4096)."));

	float CompositionGrace = 2.0f;
	FAutoConsoleVariableRef CVarCompositionGrace(TEXT("capabilities.Net.CompositionGrace"), CompositionGrace,
		TEXT("Seconds after a component's composition changed during which it sends full capability ids instead of compact indices and still decodes compact ids of the previous composition, so machines that apply the same change a little later (either way) still understand each other."));
}

void UCapabilityComponent::LogCrumb(const TCHAR* Event, const FCapabilityCrumb& Crumb, int32 EpochOverride) const
{
	if (CapabilityNetLog::IsEnabled())
	{
		CapabilityNetLog::LogCrumb(this, Event, Crumb, Crumb.CapabilityId ? FindCrumbCapability(Crumb.CapabilityId) : nullptr, EpochOverride);
	}
}

void UCapabilityComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UCapabilityComponent, ControlState);
	// Only for a channel that opens (late join, relevancy, dormancy wake): open channels follow the relay stream, which
	// already carries every change. The server rebuilds it before each relay, so it is current whenever a channel opens.
	DOREPLIFETIME_CONDITION(UCapabilityComponent, Snapshot, COND_InitialOnly);
}


bool UCapabilityComponent::IsNetworked() const
{
	return bNetworked;
}

APlayerState* UCapabilityComponent::GetControlPlayer() const
{
	return IsValid(ControlState.Player) ? ControlState.Player.Get() : nullptr;
}

APlayerState* UCapabilityComponent::ResolveControlPlayer() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	// Pawns follow possession: an override set while one player possessed it must not outlive that possession.
	if (!Pawn && IsValid(ControlPlayer) && !ControlPlayer->IsABot())
	{
		return ControlPlayer;
	}
	if (Pawn)
	{
		APlayerState* PlayerState = Pawn->GetPlayerState();
		if (IsValid(PlayerState) && !PlayerState->IsABot())
		{
			return PlayerState;
		}
	}
	return nullptr;
}

bool UCapabilityComponent::ComputeHasControl() const
{
	const AActor* Owner = GetOwner();
	if (!Owner)
	{
		return true;
	}
	const APlayerState* Player = ControlState.Player;
	if (!IsValid(Player))
	{
		return Owner->HasAuthority(); // the server decides (or the player's state is not mapped here yet)
	}
	// Only this machine's own players count: a PlayerState's Owner is not reliable on clients while actors arrive.
	const UWorld* World = GetWorld();
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	if (GameInstance)
	{
		for (const ULocalPlayer* LocalPlayer : GameInstance->GetLocalPlayers())
		{
			if (LocalPlayer && LocalPlayer->PlayerController && LocalPlayer->PlayerController->PlayerState == Player)
			{
				return true;
			}
		}
	}
	return false;
}

bool UCapabilityComponent::HasControl() const
{
	if (!bNetworked)
	{
		return true;
	}
	const AActor* Owner = GetOwner();
	if (!Owner)
	{
		return true;
	}
	const uint64 Serial = CapabilitySystem ? CapabilitySystem->GetFrameSerial() : 0;
	if (Serial != 0 && Serial == ControlCacheSerial)
	{
		return bControlCache;
	}
	const bool bControl = ComputeHasControl();
	// Cache only once roles are settled (BeginPlay done), so initial replication cannot pin a wrong answer.
	if (Serial != 0 && Owner->HasActorBegunPlay())
	{
		ControlCacheSerial = Serial;
		bControlCache = bControl;
	}
	return bControl;
}

bool UCapabilityComponent::IsOwnerConnectionControl() const
{
	const APlayerState* Player = ControlState.Player;
	const AActor* Owner = GetOwner();
	if (!IsValid(Player) || !Owner)
	{
		return false;
	}
	const UNetConnection* Connection = Owner->GetNetConnection();
	const APlayerController* Controller = Connection ? ToRawPtr(Connection->PlayerController) : nullptr;
	return Controller && Controller->PlayerState == Player;
}

void UCapabilityComponent::SetControlPlayer(APlayerState* NewControlPlayer)
{
	AActor* Owner = GetOwner();
	if (!Owner || !Owner->HasAuthority())
	{
		UE_LOG(LogCapabilities, Warning, TEXT("SetControlPlayer on %s ignored: authority only."), *GetNameSafe(Owner));
		return;
	}
	if (const APawn* Pawn = Cast<APawn>(Owner))
	{
		if (NewControlPlayer && NewControlPlayer != Pawn->GetPlayerState())
		{
			// A pawn's owner is its controller: RPCs from any other player's connection would be dropped by the engine.
			UE_LOG(LogCapabilities, Warning, TEXT("SetControlPlayer on pawn %s ignored: pawns follow possession (pass null)."), *GetNameSafe(Owner));
			return;
		}
	}
	ControlPlayer = NewControlPlayer;
	if (!Owner->IsA<APawn>() && NewControlPlayer)
	{
		// The new control side must own the actor to send its trail. When control returns to the server the old
		// owner is kept, so the previous controller's in-flight batch still reaches the server and is rejected as
		// stale explicitly instead of being dropped by the engine.
		Owner->SetOwner(NewControlPlayer->GetOwner());
	}
	RefreshControl();
}

void UCapabilityComponent::OnPawnControllerChanged(APawn* Pawn, AController* OldController, AController* NewController)
{
	// Same frame as the possession, wherever it happens (timers, PostPhysics): the epoch moves with the player.
	RefreshControl();
}

void UCapabilityComponent::RefreshControl()
{
	AActor* Owner = GetOwner();
	if (!bNetworked || !bBeganPlay || bEndingPlay || !Owner || !Owner->HasAuthority())
	{
		return;
	}
	// Compare identities, not weak-pointer liveness: a disconnecting player's state must not bump the epoch every frame.
	APlayerState* Resolved = ResolveControlPlayer();
	if (FObjectKey(Resolved) == LastResolvedControl)
	{
		return;
	}
	if (bHadControl)
	{
		// Decisions this machine made earlier in the frame are valid under the epoch they were made in: send them
		// before the epoch moves on (they reach clients ahead of the new control state).
		FlushOutgoing(true);
	}
	else
	{
		// Queued crumbs of the leaving client control side (server jitter buffer) play out under their own epoch.
		ApplyAllIncoming();
	}
	LastResolvedControl = FObjectKey(Resolved);
	ControlState.Player = Resolved;
	ControlState.Epoch = static_cast<uint16>(ControlState.Epoch + 1);
	if (ControlState.Epoch == 0)
	{
		ControlState.Epoch = 1;
	}
	OnControlChanged();
}

void UCapabilityComponent::OnRep_ControlState(const FCapabilityControlState& Previous)
{
	if (!bBeganPlay || !bNetworked)
	{
		return; // BeginPlay adopts the replicated control state
	}
	ControlCacheSerial = 0;
	// A player reference can resolve after the epoch arrived (actor not received yet): treat that like a change too.
	if (Previous.Epoch != ControlState.Epoch || ComputeHasControl() != bHadControl)
	{
		OnControlChanged();
	}
}

void UCapabilityComponent::OnControlChanged()
{
	ControlCacheSerial = 0;
	AActor* Owner = GetOwner();
	const bool bAuthority = Owner && Owner->HasAuthority();
	const bool bControlNow = ComputeHasControl();
	bHadControl = bControlNow;
	bScheduleControl = bControlNow;
	WakeAllCapabilities(); // who decides changed: sleepers re-evaluate where they run

	for (const FCapabilityCrumb& Crumb : Outgoing)
	{
		// Emitted under the old epoch and not flushed yet: the server would reject it as stale, so drop it here.
		LogCrumb(TEXT("reject-local"), Crumb, PreviousSendEpoch);
	}
	Outgoing.Reset();
	bRepublishPending = false; // the publication below covers it
	NextSeq = 1;
	NetBlockLastSeq.Reset();
	PreviousSendEpoch = ControlState.Epoch;

	if (bAuthority)
	{
		// Queued crumbs of the previous control side were accepted and relayed already: every client plays them, so the
		// server does too before the new control side's state arrives.
		ApplyAllIncoming();
		SnapshotSeq = 0;
		ServerRelay.ResetEpoch();
		MarkSnapshotStateDirty();
		// Keys the server no longer uses (no desired block, no active block) need not travel with the new control side's
		// set; nothing of the new epoch is in flight yet.
		ServerBlockKeys.RemoveAll([this](FName Key) {
			return !ServerBlocksDesired.ContainsByPredicate([Key](const FCapabilityNetBlock& Block) { return Block.Key == Key; }) &&
				!ActiveNetBlocks.ContainsByPredicate([Key](const FCapabilityNetBlock& Block) { return Block.Key == Key; });
		});
		if (GetControlPlayer())
		{
			// A client's server RPCs need an open channel on its side: no dormancy while a client decides.
			KeepAwakeForClientControl();
		}
		else if (bForcedAwake)
		{
			bForcedAwake = false;
			Owner->FlushNetDormancy(); // the new control state goes out before the actor sleeps again
			Owner->SetNetDormancy(DormancyBeforeClientControl);
		}
		else if (Owner->NetDormancy > DORM_Awake)
		{
			Owner->FlushNetDormancy(); // the new control state must reach a dormant actor's clients
		}
	}
	CapabilityNetLog::LogEpoch(this);

	if (!bControlNow)
	{
		if (bAuthority && GetControlPlayer())
		{
			SendServerBlocks(); // the new control side learns which blocks the server insists on
		}
		return;
	}

	if (!bAuthority)
	{
		// Control can arrive with the actor itself: adopt the server's state before deciding on top of it.
		if (!bSnapshotApplied && Snapshot.bValid)
		{
			bSnapshotApplied = true;
			ApplySnapshotState(true);
		}
		// Play out what the previous controller decided (already accepted by the server), then publish on top of it.
		if (IsReadyForPlayback())
		{
			ApplyAllIncoming();
		}
		Playback.Queue.Reset();
		Playback.Resync.bNeeded = false;
	}
	// New control side: publish its full crumb state so every side converges on it (these first seqs of the epoch are
	// relayed by the server even where they change nothing there).
	PublishCrumbState(false);
	if (bAuthority)
	{
		ReconcileServerBlocks(ServerBlocksDesired, ServerBlockKeys);
	}
	else
	{
		TryApplyServerBlocks();
	}
}

void UCapabilityComponent::PublishCrumbState(bool bWithNetBlocks)
{
	const TArray<TObjectPtr<UBaseCapability>> Current = Capabilities;
	for (UBaseCapability* Capability : Current)
	{
		if (Capability && Capability->GetNetMode() == ECapabilityNetMode::Crumb)
		{
			const uint32 Seq = EmitCrumb(Capability->IsActive() ? ECapabilityCrumbKind::Activate : ECapabilityCrumbKind::Deactivate, Capability,
				NAME_None, FGameplayTag(), Capability->IsActive() ? Capability->GetActivationParams().Payload : FInstancedStruct());
			if (Capability->IsActive())
			{
				Capability->ActivationSeq = Seq;
			}
		}
	}
	if (bWithNetBlocks)
	{
		for (const FCapabilityNetBlock& Block : TArray<FCapabilityNetBlock>(ActiveNetBlocks))
		{
			EmitCrumb(ECapabilityCrumbKind::Block, nullptr, Block.Key, Block.Tag, FInstancedStruct());
		}
	}
}

uint16 UCapabilityComponent::GetLogEpoch() const
{
	const bool bAuthority = GetOwner() && GetOwner()->HasAuthority();
	return (bAuthority || HasControl()) ? ControlState.Epoch : Playback.Epoch;
}

uint16 UCapabilityComponent::GetPlayedEpoch() const
{
	return (GetOwner() && GetOwner()->HasAuthority()) ? ControlState.Epoch : Playback.Epoch;
}

double UCapabilityComponent::GetControlTimeNow() const
{
	// Real time, not world time: the jitter buffer must hold in wall-clock terms even with time dilation,
	// pauses or fixed-step simulation (world time ran ~3x faster than real time in a -nullrhi Shipping run).
	return FPlatformTime::Seconds() + CapabilityTestHooks::GetClockSkew();
}

bool UCapabilityComponent::GetPlaybackControlTime(uint16 Epoch, double& OutTime) const
{
	const FCapabilityClockEstimator::FEstimate* Estimate = Clock.Find(Epoch);
	if (!Estimate)
	{
		return false;
	}
	const bool bServer = GetOwner() && GetOwner()->HasAuthority();
	const double Delay = bServer ? CapabilityNetCVars::ServerPlaybackDelay : CapabilityNetCVars::PlaybackDelay;
	OutTime = GetControlTimeNow() - Estimate->Offset - Delay;
	return true;
}

double UCapabilityComponent::GetPlaybackControlTime() const
{
	const bool bServer = GetOwner() && GetOwner()->HasAuthority();
	double Time = 0.0;
	if (GetPlaybackControlTime(GetPlayedEpoch(), Time))
	{
		return Time;
	}
	return GetControlTimeNow() - (bServer ? CapabilityNetCVars::ServerPlaybackDelay : CapabilityNetCVars::PlaybackDelay);
}

bool UCapabilityComponent::HasClockEstimate() const
{
	return Clock.Find(GetPlayedEpoch()) != nullptr;
}

void UCapabilityComponent::NoteControlTimeSample(uint16 Epoch, double ControlTime)
{
	if (FMath::IsFinite(ControlTime))
	{
		Clock.Note(Epoch, GetControlTimeNow() - ControlTime);
	}
}

bool UCapabilityComponent::IsReadyForPlayback() const
{
	return (GetOwner() && GetOwner()->HasAuthority()) || bSnapshotApplied;
}

uint32 UCapabilityComponent::EmitCrumb(ECapabilityCrumbKind Kind, const UBaseCapability* Capability, FName Name, FGameplayTag Tag,
	const FInstancedStruct& Payload)
{
	if (!bNetworked || !HasControl())
	{
		return 0;
	}
	const UScriptStruct* PayloadType = Payload.GetScriptStruct();
	if (PayloadType && PayloadType->RefLink && !(Capability && Capability->AllowsObjectReferencesInPayload()))
	{
		UE_LOG(LogCapabilities, Warning, TEXT("Crumb payload %s on %s holds object references; the server rejects it (set bAllowObjectReferencesInPayload)."),
			*PayloadType->GetName(), *GetNameSafe(Capability ? Capability->GetClass() : nullptr));
	}
	FCapabilityCrumb& Crumb = Outgoing.AddDefaulted_GetRef();
	Crumb.Seq = NextSeq++;
	Crumb.CapabilityId = Capability ? Capability->NetId : 0;
	Crumb.ControlTime = GetControlTimeNow();
	Crumb.Kind = Kind;
	Crumb.Name = Name;
	Crumb.Tag = Tag;
	Crumb.Payload = Payload;
	Crumb.SendWallTime = FPlatformTime::Seconds();
	if (Kind == ECapabilityCrumbKind::Block || Kind == ECapabilityCrumbKind::Unblock)
	{
		NetBlockLastSeq.Add(TPair<FGameplayTag, FName>(Tag, Name), Crumb.Seq);
	}
	++NetStats.Sent;
	CapabilityNetLog::LogCrumb(this, TEXT("send"), Crumb, Capability);
	if (GetOwner()->HasAuthority())
	{
		SnapshotSeq = Crumb.Seq;
		bSnapshotDirty = true;
		bSnapshotStateDirty |= Kind != ECapabilityCrumbKind::Event;
	}
	return Crumb.Seq;
}

bool UCapabilityComponent::SendsFullCapabilityIds() const
{
	return FPlatformTime::Seconds() - CompositionChangedTime <= CapabilityNetCVars::CompositionGrace;
}

bool UCapabilityComponent::NormalizeClientSampleTime(double& ControlTime)
{
	const FCapabilityServerLimits Limits = FCapabilityServerLimits::FromConsole(NetTrust);
	return ServerRelay.Clock.Normalize(ControlTime, GetControlTimeNow(), ServerRelay.Clock.Samples, Limits);
}

void UCapabilityComponent::FlushOutgoing(bool bForce)
{
	AActor* Owner = GetOwner();
	if ((Outgoing.IsEmpty() && !bRepublishPending) || !Owner || !bNetworked)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (!Owner->HasAuthority())
	{
		UNetConnection* Connection = Owner->GetNetConnection();
		const bool bChannels = Connection && Connection->Driver && !Connection->Driver->IsUsingIrisReplication();
		const UActorChannel* Channel = bChannels ? Connection->FindActorChannelRef(Owner) : nullptr;
		if (bChannels && !Channel)
		{
			// A client cannot open actor channels: a server RPC on an actor whose channel is closed (dormancy closing
			// it under us) is dropped by the engine without a word. Hold the crumbs until the server reopens it.
			if (!bHeldNoChannel)
			{
				bHeldNoChannel = true;
				bHoldWarned = false;
				HeldSince = Now;
				CapabilityNetLog::LogNote(this, FString::Printf(TEXT("held-no-channel crumbs=%d"), Outgoing.Num()));
			}
			if (!bHoldWarned && Now - HeldSince > 5.0)
			{
				bHoldWarned = true;
				UE_LOG(LogCapabilities, Warning, TEXT("%s: crumbs held for %.1f s, the actor has no channel on this client (dormancy?)."), *GetNameSafe(Owner), Now - HeldSince);
			}
			if (Outgoing.Num() > CapabilityNetCVars::MaxHeldCrumbs)
			{
				// Bounded: the decisions themselves are dropped, the state they led to is published once the channel is back.
				CapabilityNetLog::LogNote(this, FString::Printf(TEXT("held-dropped crumbs=%d"), Outgoing.Num()));
				UE_LOG(LogCapabilities, Warning, TEXT("%s: %d held crumbs dropped (no channel); the crumb state is published again when it returns."),
					*GetNameSafe(Owner), Outgoing.Num());
				for (const FCapabilityCrumb& Crumb : Outgoing)
				{
					LogCrumb(TEXT("reject-local"), Crumb);
				}
				// The server never saw these seqs: hand them out again, or its MaxSeqJump check would refuse every later
				// crumb of this epoch as a jump.
				NextSeq = Outgoing[0].Seq;
				Outgoing.Reset();
				bRepublishPending = true;
			}
			return;
		}
		if (bHeldNoChannel)
		{
			bHeldNoChannel = false;
			CapabilityNetLog::LogNote(this, FString::Printf(TEXT("channel-back crumbs=%d"), Outgoing.Num()));
		}
		if (bRepublishPending)
		{
			bRepublishPending = false;
			PublishCrumbState(true);
		}
		// Back-pressure: hold crumbs (they merge into the next batch) while half the reliable window is unacked.
		if (!bForce && Channel && Channel->NumOutRec >= RELIABLE_BUFFER / 2)
		{
			return;
		}
	}
	// One reliable RPC per actor per frame at 200+ fps would fill the reliable buffer under lag: batch at a net rate.
	if (Outgoing.IsEmpty() || (!bForce && CapabilityNetCVars::MinFlushInterval > 0.0f && Now - LastFlushTime < CapabilityNetCVars::MinFlushInterval * 0.9))
	{
		return;
	}
	LastFlushTime = Now;
	const bool bAuthority = Owner->HasAuthority();
	// Batches stay within what the receiver accepts (the server drops a client batch above MaxBatchCrumbs).
	const int32 Chunk = FMath::Max(1, bAuthority ? FMath::Min(CapabilityNetCVars::RelayBatchCrumbs, 4096)
		: FCapabilityServerLimits::FromConsole(NetTrust).MaxBatchCrumbs);
	TArray<FCapabilityCrumb> Pending = MoveTemp(Outgoing);
	Outgoing.Reset();
	for (int32 Start = 0; Start < Pending.Num(); Start += Chunk)
	{
		FCapabilityCrumbBatch Batch;
		Batch.Epoch = ControlState.Epoch;
		if (Start == 0 && Pending.Num() <= Chunk)
		{
			Batch.Crumbs = MoveTemp(Pending);
		}
		else
		{
			const int32 Count = FMath::Min(Chunk, Pending.Num() - Start);
			Batch.Crumbs.Reserve(Count);
			for (int32 Index = Start; Index < Start + Count; ++Index)
			{
				Batch.Crumbs.Add(MoveTemp(Pending[Index]));
			}
		}
		EncodeWire(Batch);
		if (bAuthority)
		{
			Batch.PrevSeq = ServerRelay.LastRelayedSeq;
			ServerRelay.LastRelayedSeq = Batch.Crumbs.Last().Seq;
			NetStats.Relayed += Batch.Crumbs.Num();
			if (Owner->NetDormancy > DORM_Awake)
			{
				Owner->FlushNetDormancy(); // a dormant actor has no open channels: wake it so the relay has somewhere to go
			}
			// A reliable multicast opens missing channels with an initial bunch right away: it must carry this state.
			RebuildServerSnapshot();
			NoteWireBatch(Batch, true);
#if WITH_DEV_AUTOMATION_TESTS
			if (bTestRemoteControl)
			{
				TestRelays.Add(Batch);
			}
#endif
			MulticastCrumbs(Batch);
		}
		else
		{
			NoteWireBatch(Batch, false);
			ServerCrumbs(Batch);
		}
		if (Batch.Crumbs.Num() == 0 || Pending.IsEmpty())
		{
			break; // the single batch took the whole array
		}
	}
}

void UCapabilityComponent::EncodeWire(FCapabilityCrumbBatch& Batch) const
{
	Batch.CompositionHash = CompositionHash;
	Batch.bIndexed = !SendsFullCapabilityIds();
	for (FCapabilityCrumb& Crumb : Batch.Crumbs)
	{
		Crumb.WireIndex = 0;
		if (Crumb.CapabilityId == 0)
		{
			continue;
		}
		if (const UBaseCapability* Capability = FindCrumbCapability(Crumb.CapabilityId))
		{
			Crumb.WireIndex = static_cast<uint16>(Capability->CrumbIndex + 1);
		}
		else
		{
			Batch.bIndexed = false; // not in the table (forged or removed meanwhile): the full id still says what it was
		}
	}
}

bool UCapabilityComponent::DecodeWire(FCapabilityCrumbBatch& Batch)
{
	if (!Batch.bIndexed)
	{
		return true;
	}
	const double Now = FPlatformTime::Seconds();
	if (Batch.CompositionHash == CompositionHash)
	{
		for (FCapabilityCrumb& Crumb : Batch.Crumbs)
		{
			if (Crumb.WireIndex > 0)
			{
				const int32 Index = Crumb.WireIndex - 1;
				Crumb.CapabilityId = CrumbTable.IsValidIndex(Index) ? CrumbTable[Index]->GetNetId() : 0;
			}
		}
		return true;
	}
	if (Batch.CompositionHash == PreviousCompositionHash && Now < PreviousCompositionUntil)
	{
		// The sender has not applied our latest composition change yet (a capability granted here a moment ago): its
		// indices still name the previous table. Ids removed meanwhile resolve to nothing here and are rejected.
		for (FCapabilityCrumb& Crumb : Batch.Crumbs)
		{
			if (Crumb.WireIndex > 0)
			{
				const int32 Index = Crumb.WireIndex - 1;
				Crumb.CapabilityId = PreviousCrumbIds.IsValidIndex(Index) ? PreviousCrumbIds[Index] : 0;
			}
		}
		return true;
	}
	++NetStats.CompositionMismatches;
	if (Now - CompositionMismatchLogTime > 10.0)
	{
		CompositionMismatchLogTime = Now;
		UE_LOG(LogCapabilities, Error,
			TEXT("%s: crumbs from a machine with a different capability composition (hash %04x, here %04x) are dropped. Every machine must give this actor the same crumb capabilities."),
			*GetNameSafe(GetOwner()), Batch.CompositionHash, CompositionHash);
	}
	if (GetOwner() && GetOwner()->HasAuthority() && GetControlPlayer() && Batch.Epoch == ControlState.Epoch && Now - CompositionMismatchNoticeTime > 1.0)
	{
		// The control client switches to full ids and publishes its state again: what this batch decided is not lost for long.
		CompositionMismatchNoticeTime = Now;
		ClientCompositionMismatch(ControlState.Epoch);
	}
	return false;
}

void UCapabilityComponent::ClientCompositionMismatch_Implementation(uint16 Epoch)
{
	if (!bBeganPlay || !bNetworked || Epoch != ControlState.Epoch || !HasControl() || GetOwner()->HasAuthority())
	{
		return;
	}
	CapabilityNetLog::LogNote(this, TEXT("composition-mismatch republish"));
	CompositionChangedTime = FPlatformTime::Seconds();
	PublishCrumbState(true);
}

void UCapabilityComponent::NoteWireBatch(const FCapabilityCrumbBatch& Batch, bool bRelay)
{
	if (!CapabilityNetLog::IsEnabled())
	{
		return;
	}
	const int32 Bits = Batch.MeasureWireBits();
	++NetStats.SentBatches;
	NetStats.SentBits += Bits;
	if (bRelay)
	{
		int32 Receivers = 0;
		const UNetDriver* Driver = GetWorld() ? GetWorld()->GetNetDriver() : nullptr;
		if (Driver)
		{
			for (UNetConnection* Connection : Driver->ClientConnections)
			{
				Receivers += (Connection && Connection->FindActorChannelRef(GetOwner())) ? 1 : 0;
			}
		}
		NetStats.RelayFanoutBits += static_cast<uint64>(Bits) * Receivers;
	}
}

void UCapabilityComponent::MulticastCrumbs_Implementation(const FCapabilityCrumbBatch& Batch)
{
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		return; // the server's own multicast echo
	}
	ReceiveBatch(const_cast<FCapabilityCrumbBatch&>(Batch), true);
}

void UCapabilityComponent::ReceiveBatch(FCapabilityCrumbBatch& Batch, bool bFromRelay)
{
	if (Batch.Crumbs.IsEmpty() || bEndingPlay)
	{
		return;
	}
	if (!bBeganPlay)
	{
		// The net mode, control side and composition are unknown until BeginPlay; keep the batch instead of guessing.
		PreBeginPlayBatches.Add(MoveTemp(Batch));
		return;
	}
	if (!bNetworked)
	{
		return; // torn off
	}
	if (!DecodeWire(Batch))
	{
		NetStats.DroppedStale += Batch.Crumbs.Num();
		for (const FCapabilityCrumb& Crumb : Batch.Crumbs)
		{
			CapabilityNetLog::LogCrumb(this, TEXT("reject-composition"), Crumb, nullptr, Batch.Epoch);
		}
		return;
	}
	if (GetOwner()->HasAuthority())
	{
		ReceiveOnServer(Batch);
		return;
	}

	// RPCs arrive before the property updates of the same packet: a batch from a newer epoch means control already
	// moved away from this machine even if the control state has not replicated yet.
	const bool bNewerThanOurs = IsNewerCapabilityEpoch(Batch.Epoch, ControlState.Epoch);
	if (HasControl() && !bNewerThanOurs)
	{
		if (Batch.Epoch != ControlState.Epoch)
		{
			NetStats.DroppedStale += Batch.Crumbs.Num();
			for (const FCapabilityCrumb& Crumb : Batch.Crumbs)
			{
				// This machine already controls a newer epoch: its own state supersedes the late history.
				LogCrumb(TEXT("superseded"), Crumb, Batch.Epoch);
			}
		}
		return; // our own crumbs relayed back, or a previous controller's late batch
	}
	if (Batch.Epoch != Playback.Epoch)
	{
		if (!IsNewerCapabilityEpoch(Batch.Epoch, Playback.Epoch))
		{
			NetStats.DroppedStale += Batch.Crumbs.Num();
			return;
		}
		// The previous epoch's tail was accepted by the server: play it out now, then switch timelines.
		if (IsReadyForPlayback())
		{
			ApplyAllIncoming();
		}
		ResetPlayback(Batch.Epoch);
	}
	// Gap detection: the server relayed crumbs of this epoch that never reached us (dormancy, relevancy, late join).
	const uint32 Have = Playback.Have();
	const double LastControlTime = Batch.Crumbs.Last().ControlTime;
	const int32 Received = Batch.Crumbs.Num();
	const FCapabilityPlayback::FEnqueueResult Queued = Playback.Enqueue(MoveTemp(Batch.Crumbs), Batch.PrevSeq, [this, &Batch](const FCapabilityCrumb& Crumb) {
		LogCrumb(TEXT("recv"), Crumb, Batch.Epoch);
	});
	NetStats.Received += Received;
	if (bSnapshotApplied && Queued.bGap)
	{
		Playback.NoteGap(Batch.Epoch, Batch.PrevSeq, FPlatformTime::Seconds());
		CapabilityNetLog::LogNote(this, FString::Printf(TEXT("gap epoch=%u have=%u prev=%u"), Batch.Epoch, Have, Batch.PrevSeq));
	}
	NoteControlTimeSample(Batch.Epoch, LastControlTime);
	NetStats.MaxQueue = FMath::Max<uint32>(NetStats.MaxQueue, Playback.Queue.Num());
	if (Playback.Resync.bNeeded)
	{
		TryResync();
	}
}

void UCapabilityComponent::ResetPlayback(uint16 NewEpoch)
{
	Playback.Reset(NewEpoch); // also drops a gap of another epoch
}

void UCapabilityComponent::ApplyDueCrumbs()
{
	if (Playback.TakeResyncStall(FPlatformTime::Seconds()))
	{
		// The snapshot only travels when a channel opens: a gap on an open channel cannot be repaired from it.
		CapabilityNetLog::LogNote(this, FString::Printf(TEXT("resync-stalled epoch=%u need=%u have=%u"), Playback.Resync.Epoch, Playback.Resync.Seq, Playback.LastAppliedSeq));
		UE_LOG(LogCapabilities, Warning, TEXT("%s: crumb gap up to seq %u not repaired after 2 s."), *GetNameSafe(GetOwner()), Playback.Resync.Seq);
	}
	if (Playback.Queue.IsEmpty() || !IsReadyForPlayback())
	{
		return;
	}
	const bool bServer = GetOwner()->HasAuthority();
	const double Delay = bServer ? CapabilityNetCVars::ServerPlaybackDelay : CapabilityNetCVars::PlaybackDelay;
	const uint16 Epoch = GetPlayedEpoch();
	const FCapabilityServerLimits Limits = FCapabilityServerLimits::FromConsole(NetTrust);
	FCapabilityCrumbBatch Relay;
	Relay.Epoch = ControlState.Epoch;
	Relay.PrevSeq = ServerRelay.LastRelayedSeq;
	while (!Playback.Queue.IsEmpty())
	{
		const FCapabilityClockEstimator::FEstimate* Estimate = Clock.Find(Epoch);
		if (Delay > 0.0 && Estimate)
		{
			const double ControlTime = Playback.Queue.Front().ControlTime;
			const double Now = GetControlTimeNow();
			if (FCapabilityPlayback::ShouldHold(ControlTime, Estimate->Offset, Delay, Now, CapabilityNetCVars::MaxHold))
			{
				break;
			}
			// Stamped further ahead of the clock estimate than any honest control clock runs: holding it would hold every
			// crumb behind it. Play it now.
			if (ControlTime + Estimate->Offset + Delay > Now && !Playback.bHoldLimitLogged)
			{
				Playback.bHoldLimitLogged = true;
				CapabilityNetLog::LogNote(this, FString::Printf(TEXT("hold-limit seq=%u ahead=%.3f"), Playback.Queue.Front().Seq, ControlTime + Estimate->Offset + Delay - Now));
			}
		}
		// Pop before applying: user code may reset or refill the queue (control change, resync).
		FCapabilityCrumb Crumb = Playback.Queue.PopFront();
		if (bServer)
		{
			ServerAcceptCrumb(MoveTemp(Crumb), Relay, Limits);
		}
		else
		{
			ApplyCrumb(Crumb);
		}
		if (bEndingPlay || !bNetworked || (bServer && ControlState.Epoch != Relay.Epoch))
		{
			break;
		}
	}
	if (bServer)
	{
		SendRelay(Relay);
	}
}

void UCapabilityComponent::ApplyAllIncoming()
{
	if (Playback.Queue.IsEmpty() || !IsReadyForPlayback())
	{
		return;
	}
	TArray<FCapabilityCrumb> Tail = Playback.Queue.TakeAll();
	if (GetOwner()->HasAuthority())
	{
		const FCapabilityServerLimits Limits = FCapabilityServerLimits::FromConsole(NetTrust);
		FCapabilityCrumbBatch Relay;
		Relay.Epoch = ControlState.Epoch;
		Relay.PrevSeq = ServerRelay.LastRelayedSeq;
		for (FCapabilityCrumb& Crumb : Tail)
		{
			ServerAcceptCrumb(MoveTemp(Crumb), Relay, Limits);
		}
		if (!bEndingPlay)
		{
			SendRelay(Relay);
		}
		return;
	}
	for (const FCapabilityCrumb& Crumb : Tail)
	{
		ApplyCrumb(Crumb);
	}
}

void UCapabilityComponent::ApplyCrumb(const FCapabilityCrumb& Crumb)
{
	Playback.LastAppliedSeq = Crumb.Seq;
	++NetStats.Applied;
	UBaseCapability* Capability = Crumb.CapabilityId ? FindCrumbCapability(Crumb.CapabilityId) : nullptr;
	const bool bAuthority = GetOwner() && GetOwner()->HasAuthority();
	if (CapabilityNetLog::IsEnabled())
	{
		CapabilityNetLog::LogCrumb(this, TEXT("apply"), Crumb, Capability, GetPlayedEpoch());
	}
	if (bAuthority)
	{
		SnapshotSeq = Crumb.Seq;
		bSnapshotDirty = true;
		bSnapshotStateDirty |= Crumb.Kind != ECapabilityCrumbKind::Event;
	}
	if (Crumb.bWireNameRefused)
	{
		UE_LOG(LogCapabilities, Warning, TEXT("Crumb %u on %s carries a name this process refused to create (capabilities.Net.MaxWireNames); skipped."),
			Crumb.Seq, *GetNameSafe(GetOwner()));
		return;
	}
	switch (Crumb.Kind)
	{
	case ECapabilityCrumbKind::Activate:
	case ECapabilityCrumbKind::Deactivate:
	case ECapabilityCrumbKind::Event:
		if (!Capability)
		{
			UE_LOG(LogCapabilities, Warning, TEXT("Crumb for unknown capability id %u on %s (composition differs between machines?)."),
				Crumb.CapabilityId, *GetNameSafe(GetOwner()));
			break;
		}
		if (Crumb.Kind == ECapabilityCrumbKind::Activate)
		{
			Capability->ApplyReplayedActivation(Crumb);
		}
		else if (Crumb.Kind == ECapabilityCrumbKind::Deactivate)
		{
			Capability->ApplyReplayedDeactivation(Crumb);
		}
		else
		{
			Capability->OnCrumbEvent(Crumb.Name, Crumb.Payload);
		}
		break;
	case ECapabilityCrumbKind::Block:
		ApplyNetBlock(Crumb.Tag, Crumb.Name, true);
		break;
	case ECapabilityCrumbKind::Unblock:
		ApplyNetBlock(Crumb.Tag, Crumb.Name, false);
		break;
	}
}

UObject* UCapabilityComponent::GetNetInstigator(FName Key)
{
	TObjectPtr<UCapabilityNetInstigator>& Found = NetInstigators.FindOrAdd(Key);
	if (!Found)
	{
		Found = NewObject<UCapabilityNetInstigator>(this, MakeUniqueObjectName(this, UCapabilityNetInstigator::StaticClass(), Key));
	}
	return Found;
}

void UCapabilityComponent::ApplyNetBlock(FGameplayTag Tag, FName Key, bool bBlock)
{
	if (!Tag.IsValid())
	{
		return;
	}
	const int32 Existing = ActiveNetBlocks.IndexOfByKey(FCapabilityNetBlock{Tag, Key});
	if (bBlock)
	{
		BlockCapabilities(Tag, GetNetInstigator(Key));
		if (Existing == INDEX_NONE)
		{
			ActiveNetBlocks.Add({Tag, Key});
		}
		return;
	}
	// Lifting never creates anything: a key without an instigator has no claim to remove.
	if (const TObjectPtr<UCapabilityNetInstigator>* Instigator = NetInstigators.Find(Key))
	{
		UnblockCapabilities(Tag, *Instigator);
	}
	if (Existing != INDEX_NONE)
	{
		ActiveNetBlocks.RemoveAt(Existing);
	}
	ReleaseNetKeyIfUnused(Key);
}

void UCapabilityComponent::ReleaseNetKeyIfUnused(FName Key)
{
	if (ActiveNetBlocks.ContainsByPredicate([Key](const FCapabilityNetBlock& Block) { return Block.Key == Key; }))
	{
		return;
	}
	// The instigator only carries claims of active blocks; the object goes with the next GC.
	NetInstigators.Remove(Key);
	if (GetOwner() && GetOwner()->HasAuthority() &&
		!ServerBlocksDesired.ContainsByPredicate([Key](const FCapabilityNetBlock& Block) { return Block.Key == Key; }))
	{
		ServerBlockKeys.Remove(Key);
	}
}

void UCapabilityComponent::NetBlockCapabilities(FGameplayTag Tag, FName InstigatorKey)
{
	if (!Tag.IsValid() || InstigatorKey.IsNone() || CapabilityTestHooks::IsQuiescing())
	{
		return;
	}
	const FCapabilityNetBlock Block{Tag, InstigatorKey};
	if (!bNetworked)
	{
		ApplyNetBlock(Tag, InstigatorKey, true);
		return;
	}
	if (GetOwner()->HasAuthority())
	{
		ServerBlockKeys.AddUnique(InstigatorKey);
		ServerBlocksDesired.AddUnique(Block);
		if (!HasControl())
		{
			SendServerBlocks();
			return;
		}
	}
	else if (!HasControl())
	{
		UE_LOG(LogCapabilities, Warning, TEXT("NetBlockCapabilities on %s from a client without control is ignored; route it through the server."),
			*GetNameSafe(GetOwner()));
		return;
	}
	if (!ActiveNetBlocks.Contains(Block))
	{
		ApplyNetBlock(Tag, InstigatorKey, true);
		EmitCrumb(ECapabilityCrumbKind::Block, nullptr, InstigatorKey, Tag, FInstancedStruct());
	}
}

void UCapabilityComponent::NetUnblockCapabilities(FGameplayTag Tag, FName InstigatorKey)
{
	if (!Tag.IsValid() || InstigatorKey.IsNone() || CapabilityTestHooks::IsQuiescing())
	{
		return;
	}
	const FCapabilityNetBlock Block{Tag, InstigatorKey};
	if (!bNetworked)
	{
		ApplyNetBlock(Tag, InstigatorKey, false);
		return;
	}
	if (GetOwner()->HasAuthority())
	{
		ServerBlocksDesired.Remove(Block);
		if (!HasControl())
		{
			SendServerBlocks();
			return;
		}
	}
	else if (!HasControl())
	{
		UE_LOG(LogCapabilities, Warning, TEXT("NetUnblockCapabilities on %s from a client without control is ignored."), *GetNameSafe(GetOwner()));
		return;
	}
	if (ActiveNetBlocks.Contains(Block))
	{
		ApplyNetBlock(Tag, InstigatorKey, false);
		EmitCrumb(ECapabilityCrumbKind::Unblock, nullptr, InstigatorKey, Tag, FInstancedStruct());
	}
}

void UCapabilityComponent::SendServerBlocks()
{
	if (!bNetworked || !GetOwner()->HasAuthority() || !GetControlPlayer() || HasControl())
	{
		return;
	}
	ClientServerBlocks(ControlState.Epoch, ServerBlocksDesired, ServerBlockKeys);
}

void UCapabilityComponent::ClientServerBlocks_Implementation(uint16 Epoch, const TArray<FCapabilityNetBlock>& Desired, const TArray<FName>& ServerKeys)
{
	if (!GetOwner() || GetOwner()->HasAuthority())
	{
		return; // the server's own desired set (a call run locally, e.g. offline)
	}
	if (bPendingServerBlocks && IsNewerCapabilityEpoch(PendingServerBlocksEpoch, Epoch))
	{
		return; // we already hold the set of a newer epoch
	}
	ServerBlocksDesired = Desired;
	ServerBlockKeys = ServerKeys;
	PendingServerBlocksEpoch = Epoch;
	bPendingServerBlocks = true;
	TryApplyServerBlocks();
}

void UCapabilityComponent::TryApplyServerBlocks()
{
	if (!bPendingServerBlocks || !bBeganPlay || !bNetworked || GetOwner()->HasAuthority())
	{
		return;
	}
	if (IsNewerCapabilityEpoch(ControlState.Epoch, PendingServerBlocksEpoch))
	{
		bPendingServerBlocks = false; // control moved on; the next holder gets its own set
		return;
	}
	if (PendingServerBlocksEpoch != ControlState.Epoch || !HasControl())
	{
		return; // the RPC overtook the control state (RPCs are processed before properties): wait for it
	}
	bPendingServerBlocks = false;
	ReconcileServerBlocks(ServerBlocksDesired, ServerBlockKeys);
}

void UCapabilityComponent::ReconcileServerBlocks(const TArray<FCapabilityNetBlock>& Desired, const TArray<FName>& ServerKeys)
{
	const TArray<FCapabilityNetBlock> Current = ActiveNetBlocks;
	for (const FCapabilityNetBlock& Block : Current)
	{
		if (ServerKeys.Contains(Block.Key) && !Desired.Contains(Block))
		{
			ApplyNetBlock(Block.Tag, Block.Key, false);
			EmitCrumb(ECapabilityCrumbKind::Unblock, nullptr, Block.Key, Block.Tag, FInstancedStruct());
		}
	}
	for (const FCapabilityNetBlock& Block : Desired)
	{
		if (!ActiveNetBlocks.Contains(Block))
		{
			ApplyNetBlock(Block.Tag, Block.Key, true);
			EmitCrumb(ECapabilityCrumbKind::Block, nullptr, Block.Key, Block.Tag, FInstancedStruct());
		}
	}
}

void UCapabilityComponent::ClientCrumbRejected_Implementation(uint16 Epoch, uint32 Seq, ECapabilityCrumbKind Kind, uint32 CapabilityId,
	FGameplayTag Tag, FName Key)
{
	if (!bBeganPlay || !bNetworked || Epoch != ControlState.Epoch || !HasControl())
	{
		return; // control moved on: the new control side's published state is what counts
	}
	++NetStats.Reconciled;
	CapabilityNetLog::LogNote(this, FString::Printf(TEXT("reconcile seq=%u kind=%u"), Seq, static_cast<uint32>(Kind)));
	switch (Kind)
	{
	case ECapabilityCrumbKind::Activate:
		if (UBaseCapability* Capability = FindCrumbCapability(CapabilityId))
		{
			if (Capability->IsActive() && Capability->ActivationSeq == Seq)
			{
				Capability->ApplyRejectedActivation();
			}
		}
		break;
	case ECapabilityCrumbKind::Block:
	case ECapabilityCrumbKind::Unblock:
		if (const uint32* Latest = NetBlockLastSeq.Find(TPair<FGameplayTag, FName>(Tag, Key)); !Latest || *Latest != Seq)
		{
			break; // a newer block or unblock of the same (tag, key) followed: it stands
		}
		if (Kind == ECapabilityCrumbKind::Block && ActiveNetBlocks.Contains(FCapabilityNetBlock{Tag, Key}))
		{
			ApplyNetBlock(Tag, Key, false);
		}
		else if (Kind == ECapabilityCrumbKind::Unblock && !ActiveNetBlocks.Contains(FCapabilityNetBlock{Tag, Key}))
		{
			ApplyNetBlock(Tag, Key, true);
		}
		break;
	default:
		break;
	}
}

void UCapabilityComponent::RebuildServerSnapshot()
{
	if (!bSnapshotDirty)
	{
		return;
	}
	bSnapshotDirty = false;
	if (AActor* Owner = GetOwner(); Owner && Owner->NetDormancy > DORM_Awake)
	{
		Owner->FlushNetDormancy();
	}
	++NetStats.SnapshotUpdates;
	Snapshot.bValid = true;
	Snapshot.Epoch = ControlState.Epoch;
	Snapshot.LastSeq = SnapshotSeq;
	if (!bSnapshotStateDirty)
	{
		return; // only events since the last rebuild: the active set and blocks are what they were
	}
	bSnapshotStateDirty = false;
	Snapshot.Active.Reset();
	for (const UBaseCapability* Capability : Capabilities)
	{
		if (Capability && Capability->GetNetMode() == ECapabilityNetMode::Crumb && Capability->IsActive())
		{
			FCapabilityNetSnapshotEntry& Entry = Snapshot.Active.AddDefaulted_GetRef();
			Entry.CapabilityId = Capability->NetId;
			Entry.Payload = Capability->GetActivationParams().Payload;
		}
	}
	Snapshot.NetBlocks = ActiveNetBlocks;
}

void UCapabilityComponent::OnRep_Snapshot()
{
	CapabilityNetLog::LogNote(this, FString::Printf(TEXT("onrep-snapshot valid=%d applied=%d seq=%u"), Snapshot.bValid ? 1 : 0, bSnapshotApplied ? 1 : 0, Snapshot.LastSeq));
	if (!bBeganPlay)
	{
		bSnapshotPendingApply = true;
		return;
	}
	if (!bNetworked || !Snapshot.bValid || !GetOwner() || GetOwner()->HasAuthority())
	{
		return;
	}
	if (!bSnapshotApplied)
	{
		// First state of this actor on this machine, control side included: a client handed control of an actor it
		// had never received would otherwise start with nothing active and no server blocks.
		bSnapshotApplied = true;
		ApplySnapshotState(true);
		return;
	}
	TryResync();
}

void UCapabilityComponent::ApplySnapshotState(bool bFirst)
{
	const bool bControl = HasControl();
	if (!bControl)
	{
		if (Snapshot.Epoch != Playback.Epoch && IsNewerCapabilityEpoch(Snapshot.Epoch, Playback.Epoch))
		{
			ResetPlayback(Snapshot.Epoch);
		}
		if (Snapshot.Epoch == Playback.Epoch)
		{
			Playback.LastAppliedSeq = FMath::Max(Playback.LastAppliedSeq, Snapshot.LastSeq);
			Playback.Queue.DropThrough(Snapshot.LastSeq);
		}
	}
	const TArray<TObjectPtr<UBaseCapability>> Current = Capabilities;
	for (UBaseCapability* Capability : Current)
	{
		if (!Capability || Capability->GetNetMode() != ECapabilityNetMode::Crumb || !Capabilities.Contains(Capability))
		{
			continue;
		}
		const FCapabilityNetSnapshotEntry* Entry = Snapshot.Active.FindByPredicate(
			[Capability](const FCapabilityNetSnapshotEntry& It) { return It.CapabilityId == Capability->NetId; });
		FCapabilityCrumb Crumb;
		Crumb.CapabilityId = Capability->NetId;
		// The snapshot has no decision time: the playback position now is the closest (0 would read as decades ago).
		Crumb.ControlTime = GetPlaybackControlTime();
		if (Entry && !Capability->IsActive())
		{
			Crumb.Payload = Entry->Payload;
			Capability->ApplyReplayedActivation(Crumb);
		}
		else if (!Entry && Capability->IsActive() && !bFirst && !bControl)
		{
			Capability->ApplyReplayedDeactivation(Crumb);
		}
	}
	if (!bFirst && !bControl)
	{
		const TArray<FCapabilityNetBlock> CurrentBlocks = ActiveNetBlocks;
		for (const FCapabilityNetBlock& Block : CurrentBlocks)
		{
			if (!Snapshot.NetBlocks.Contains(Block))
			{
				ApplyNetBlock(Block.Tag, Block.Key, false);
			}
		}
	}
	for (const FCapabilityNetBlock& Block : Snapshot.NetBlocks)
	{
		if (!ActiveNetBlocks.Contains(Block))
		{
			ApplyNetBlock(Block.Tag, Block.Key, true);
		}
	}
	CapabilityNetLog::LogNote(this, FString::Printf(TEXT("snapshot epoch=%u seq=%u active=%d blocks=%d first=%d ctl=%d"), Snapshot.Epoch,
		Snapshot.LastSeq, Snapshot.Active.Num(), Snapshot.NetBlocks.Num(), bFirst ? 1 : 0, bControl ? 1 : 0));
}

void UCapabilityComponent::TryResync()
{
	if (!Playback.Resync.bNeeded || !bSnapshotApplied || !Snapshot.bValid || HasControl())
	{
		return;
	}
	if (!Playback.SnapshotCoversResync(Snapshot.Epoch, Snapshot.LastSeq))
	{
		return; // the server's state has not caught up with the gap yet; the next snapshot update will
	}
	CapabilityNetLog::LogNote(this, FString::Printf(TEXT("resync epoch=%u from=%u to=%u"), Snapshot.Epoch, Playback.LastAppliedSeq, Snapshot.LastSeq));
	Playback.ClearResync();
	++NetStats.Resyncs;
	// Crumbs we do hold up to the snapshot still play in order (events), then the state is forced to the snapshot.
	if (Snapshot.Epoch == Playback.Epoch)
	{
		while (!Playback.Queue.IsEmpty() && Playback.Queue.Front().Seq <= Snapshot.LastSeq)
		{
			ApplyCrumb(Playback.Queue.PopFront());
		}
	}
	ApplySnapshotState(false);
}

void UCapabilityComponent::DestroyOwnerAfterCrumbs()
{
	AActor* Owner = GetOwner();
	if (!Owner || !Owner->HasAuthority())
	{
		return;
	}
	if (!bNetworked || !CapabilitySystem || bEndingPlay)
	{
		Owner->Destroy();
		return;
	}
	bDestroyAfterCrumbs = true;
}

void UCapabilityComponent::TearOffOwnerAfterCrumbs()
{
	AActor* Owner = GetOwner();
	if (!Owner || !Owner->HasAuthority())
	{
		return;
	}
	if (!bNetworked || !CapabilitySystem)
	{
		Owner->TearOff();
		return;
	}
	bTearOffAfterCrumbs = true;
}

void UCapabilityComponent::FlushCrumbsNow()
{
	if (bNetworked && HasControl())
	{
		FlushOutgoing(true);
	}
}

void UCapabilityComponent::RunDeferredOwnerActions()
{
	if (!bDestroyAfterCrumbs && !bTearOffAfterCrumbs)
	{
		return;
	}
	AActor* Owner = GetOwner();
	FlushOutgoing(true);
	if (bTearOffAfterCrumbs)
	{
		bTearOffAfterCrumbs = false;
		Owner->TearOff();
		GoOffline();
	}
	if (bDestroyAfterCrumbs)
	{
		bDestroyAfterCrumbs = false;
		Owner->Destroy();
	}
}

void UCapabilityComponent::CheckTearOff()
{
	const AActor* Owner = GetOwner();
	if (!bNetworked || !Owner)
	{
		return;
	}
	// Server: TearOff(). Client: a torn-off actor becomes ROLE_Authority locally.
	if (Owner->GetTearOff() || (bStartedRemote && Owner->GetLocalRole() == ROLE_Authority))
	{
		GoOffline();
	}
}

void UCapabilityComponent::GoOffline()
{
	if (!bNetworked)
	{
		return;
	}
	// Server: after TearOff() the engine discards the actor's RPCs (net.DiscardTornOffActorRPCs), so pending crumbs
	// only go out through TearOffOwnerAfterCrumbs(). Client: play what arrived before the tear-off.
	ApplyAllIncoming();
	CapabilityNetLog::LogNote(this, TEXT("offline"));
	Outgoing.Reset();
	Playback.Queue.Reset();
	bNetworked = false;
	ControlCacheSerial = 0;
	WakeAllCapabilities(); // every capability decides locally from now on
}

void UCapabilityComponent::LogState() const
{
	if (!bNetworked || !CapabilityNetLog::IsEnabled())
	{
		return;
	}
	TArray<FString> Active;
	for (const UBaseCapability* Capability : Capabilities)
	{
		if (Capability && Capability->GetNetMode() == ECapabilityNetMode::Crumb && Capability->IsActive())
		{
			Active.Add(Capability->GetClass()->GetName());
		}
	}
	TArray<FString> Blocks;
	for (const FCapabilityNetBlock& Block : ActiveNetBlocks)
	{
		Blocks.Add(FString::Printf(TEXT("%s/%s"), *Block.Tag.ToString(), *Block.Key.ToString()));
	}
	Active.Sort();
	Blocks.Sort();
	CapabilityNetLog::LogNote(this, FString::Printf(TEXT("state active=%s blocks=%s queue=%d resync=%d"),
		Active.IsEmpty() ? TEXT("-") : *FString::Join(Active, TEXT(",")), Blocks.IsEmpty() ? TEXT("-") : *FString::Join(Blocks, TEXT(",")),
		Playback.Queue.Num(), Playback.Resync.bNeeded ? 1 : 0));
}

void UCapabilityComponent::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	UCapabilityComponent* This = CastChecked<UCapabilityComponent>(InThis);
	auto AddCrumb = [&Collector](FCapabilityCrumb& Crumb) { Crumb.Payload.AddStructReferencedObjects(Collector); };
	for (FCapabilityCrumb& Crumb : This->Outgoing)
	{
		AddCrumb(Crumb);
	}
	for (FCapabilityCrumbBatch& Batch : This->PreBeginPlayBatches)
	{
		for (FCapabilityCrumb& Crumb : Batch.Crumbs)
		{
			AddCrumb(Crumb);
		}
	}
	This->Playback.Queue.ForEachQueued(AddCrumb);
}
