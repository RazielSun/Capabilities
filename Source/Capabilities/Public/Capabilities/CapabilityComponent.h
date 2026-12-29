// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityCrumbTrail.h"
#include "Capabilities/CapabilityServerRelay.h"
#include "Capabilities/CapabilityTagClaims.h"
#include "Capabilities/CapabilityTypes.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectGlobals.h"

#include "CapabilityComponent.generated.h"

class AController;
class APawn;
class APlayerState;
class UCapabilitySystem;
struct FInputActionValue;

/** Fired when the first claim makes a published tag active (bActive) or the last claim clears it. */
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnCapabilityActiveTagChanged, FGameplayTag /*Tag*/, bool /*bActive*/);
/** Blueprint twin of FOnCapabilityActiveTagChanged (same edges; broadcast only while something is bound). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnCapabilityActiveTagChangedBP, FGameplayTag, Tag, bool, bActive);

UCLASS(ClassGroup = (Capabilities), meta = (BlueprintSpawnableComponent))
class CAPABILITIES_API UCapabilityComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UCapabilityComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	/** Payloads of queued crumbs (outgoing, held before BeginPlay, waiting for playback) may hold object references. */
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	UFUNCTION(BlueprintCallable, Category = "Capability")
	UBaseCapability* AddCapability(TSubclassOf<UBaseCapability> CapabilityClass);

	/** Declares a capability class for creation at BeginPlay. Safe to call repeatedly in constructors. */
	template <typename T>
	void AddDefaultCapability()
	{
		static_assert(TIsDerivedFrom<T, UBaseCapability>::IsDerived, "T must derive from UBaseCapability");
		for (const UBaseCapability* Capability : InstancedCapabilities)
		{
			if (Capability && Capability->GetClass() == T::StaticClass())
			{
				return;
			}
		}
		DefaultCapabilities.AddUnique(T::StaticClass());
	}

	/**
	 * Creates a constructor-authored, configurable capability instance owned by this component.
	 * Must be called from the owning UObject's constructor with its active ObjectInitializer.
	 */
	template <typename T>
	T* CreateDefaultCapability(const FObjectInitializer& ObjectInitializer, FName SubobjectName)
	{
		static_assert(TIsDerivedFrom<T, UBaseCapability>::IsDerived, "T must derive from UBaseCapability");
		checkf(SubobjectName != NAME_None, TEXT("A default capability needs a stable subobject name."));

		for (UBaseCapability* Capability : InstancedCapabilities)
		{
			if (Capability && Capability->GetClass() == T::StaticClass())
			{
				return CastChecked<T>(Capability);
			}
		}

		DefaultCapabilities.Remove(T::StaticClass());
		T* Capability = ObjectInitializer.CreateDefaultSubobject<T>(this, SubobjectName);
		checkf(Capability, TEXT("Failed to create default capability %s."), *T::StaticClass()->GetName());
		InstancedCapabilities.Add(Capability);
		return Capability;
	}

	/** Requests an existing exact capability class. Never changes the actor's capability composition. */
	UFUNCTION(BlueprintCallable, Category = "Capability")
	bool RequestCapability(TSubclassOf<UBaseCapability> CapabilityClass);

	template <typename T>
	bool RequestCapability()
	{
		static_assert(TIsDerivedFrom<T, UBaseCapability>::IsDerived, "T must derive from UBaseCapability");
		return RequestCapability(T::StaticClass());
	}

	void RemoveCapability(UBaseCapability* Capability);

	template <typename T>
	T* FindCapability() const
	{
		// The exact class first (a composition may hold a base and its subclass, e.g. a state camera and the downed
		// camera derived from it), then the first subclass, so a Blueprint or derived capability is still found.
		T* Derived = nullptr;
		for (UBaseCapability* Capability : Capabilities)
		{
			if (!Capability) continue;
			if (Capability->GetClass() == T::StaticClass()) return static_cast<T*>(Capability);
			if (!Derived && Capability->IsA(T::StaticClass())) Derived = static_cast<T*>(Capability);
		}
		return Derived;
	}

	UBaseCapability* FindCapability(TSubclassOf<UBaseCapability> CapabilityClass) const;
	UBaseCapability* FindCapabilityByNetId(uint32 NetId) const;

	/**
	 * Routes a semantic value synchronously to composed capabilities that no blocker of someone else holds, active or
	 * not (a capability's own claims never withhold its input).
	 */
	void RouteInput(FGameplayTag InputTag, const FInputActionValue& Value);

	/** No blocker vetoes the capability: one of someone else's claims matches its tags (see IsBlockedByOthers). */
	bool CanActivate(const UBaseCapability* Capability) const;
	bool IsRegistered() const { return bRegistered; }
	bool IsEndingPlay() const { return bEndingPlay; }
	const TArray<TObjectPtr<UBaseCapability>>& GetCapabilities() const { return Capabilities; }

	const TMap<FGameplayTag, FCapabilityTagEntry>& GetBlockedTagClaims() const { return Claims.GetBlocked(); }
	const TMap<FGameplayTag, FCapabilityTagEntry>& GetActiveTagClaims() const { return Claims.GetActive(); }
	const FCapabilityTagClaims& GetClaims() const { return Claims; }

	/** A blocker on this tag or one of its parents, whoever claims it (a tag question: no capability to ignore). */
	UFUNCTION(BlueprintPure, Category = "Capability")
	bool IsBlocked(FGameplayTag Tag) const;
	/** Local claim. On a networked actor call it from OnActivated/OnDeactivated so every side reproduces it. */
	void BlockCapabilities(FGameplayTag Tag, UObject* Instigator);
	void UnblockCapabilities(FGameplayTag Tag, UObject* Instigator);
	/** The tag or one of its children is published on this actor. */
	UFUNCTION(BlueprintPure, Category = "Capability")
	bool HasActiveTag(FGameplayTag Tag) const;
	/** The composed capability of this class (the exact class first, then a subclass, as FindCapability<T>) is active. */
	UFUNCTION(BlueprintPure, Category = "Capability")
	bool IsCapabilityActive(TSubclassOf<UBaseCapability> CapabilityClass) const;
	void AddActiveTag(FGameplayTag Tag, UObject* Instigator);
	void RemoveActiveTag(FGameplayTag Tag, UObject* Instigator);

	/** Edge-only publication of active-tag claims; duplicate claims never repeat an edge. Claim semantics are unchanged. */
	FOnCapabilityActiveTagChanged OnActiveTagChanged;

	/** The same edges for Blueprint (read-only: a listener observes, it cannot veto or change a claim). */
	UPROPERTY(BlueprintAssignable, Category = "Capability")
	FOnCapabilityActiveTagChangedBP OnActiveTagChangedBP;

	// ---------------------------------------------------------------- Network

	/** True when the world is networked and the owner replicates. Offline every capability decides locally. */
	bool IsNetworked() const { return bNetworked; }
	/** True on the machine that decides for this actor: the owning client for player pawns, the server otherwise. */
	bool HasControl() const;
	/** The player whose machine has control, or null when the server has it (replicated with the epoch). */
	APlayerState* GetControlPlayer() const;
	uint16 GetControlEpoch() const { return ControlState.Epoch; }
	/** Epoch of the trail this machine sends (control) or plays back (remote); what crumb logs are keyed by. */
	uint16 GetLogEpoch() const;

	/**
	 * Authority only. Hands control of this actor to a player's machine (null = server) and starts a new control
	 * epoch; crumbs of the previous epoch are dropped. Non-pawn owners get the player's controller as Owner so the
	 * new control side can send its trail. Pawns follow possession: only null (follow possession) is accepted.
	 */
	UFUNCTION(BlueprintCallable, Category = "Capability|Network")
	void SetControlPlayer(APlayerState* NewControlPlayer);

	/**
	 * Network block keyed by a net-stable name. Called on the server it is a server-owned block: the server keeps the
	 * desired set, re-asserts it on every control change and refuses an Unblock of it from the control side. While a
	 * client has control the block reaches the other machines through that client's trail (a round trip later); under
	 * Validated trust the server refuses activations it forbids in the meantime, under Trusted it relies on the client.
	 * Called on a client with control it is that control side's own block. Keys should come from a small fixed set
	 * (per source type, not per source instance): each active key costs an instigator object.
	 */
	void NetBlockCapabilities(FGameplayTag Tag, FName InstigatorKey);
	void NetUnblockCapabilities(FGameplayTag Tag, FName InstigatorKey);

	/** Real seconds (FPlatformTime) on this machine: the control-side timestamp of crumbs and movement samples. */
	double GetControlTimeNow() const;
	/** Remote side: control-side time being played back now for the current playback epoch. */
	double GetPlaybackControlTime() const;
	/** Same for a given control epoch (each control machine has its own clock); false without an estimate. */
	bool GetPlaybackControlTime(uint16 Epoch, double& OutTime) const;
	/** Feeds the clock-offset estimate of one control epoch (crumb batches and movement samples). */
	void NoteControlTimeSample(uint16 Epoch, double ControlTime);
	bool HasClockEstimate() const;
	/** True once a remote client may apply crumbs (it has received the server snapshot). */
	bool IsReadyForPlayback() const;
	/** Server: true when the owner's connection belongs to the current control player (RPC sender check). */
	bool IsOwnerConnectionControl() const;

	const FCapabilityNetStats& GetNetStats() const { return NetStats; }
	int32 GetIncomingQueueNum() const { return Playback.Queue.Num(); }
	uint32 GetLastAppliedSeq() const { return Playback.LastAppliedSeq; }
	uint32 GetNextSeq() const { return NextSeq; }
	const TArray<FCapabilityNetBlock>& GetNetBlocks() const { return ActiveNetBlocks; }
	/** 16-bit name of this component's crumb capabilities (class ids); machines must agree on it to use compact ids. */
	uint16 GetCompositionHash() const { return CompositionHash; }
	/** True while this machine sends full capability ids (CompositionGrace after a composition change). */
	bool SendsFullCapabilityIds() const;
	/** Trust this server gives a client control side of this actor (NetTrust, or capabilities.Net.Trusted). */
	ECapabilityNetTrust GetNetTrust() const { return FCapabilityServerLimits::ResolveTrust(NetTrust); }
	/** Server: clamps a client movement sample time like crumb times (same clock anchor); false = it had to. */
	bool NormalizeClientSampleTime(double& ControlTime);

	/**
	 * Authority: destroys (or tears off) the owner at the end of this frame, after this frame's crumbs and relays went
	 * out. The engine refuses RPCs from an actor once Destroy()/TearOff() was called, so a "Boom" event raised in the
	 * same frame as a direct Destroy() never reaches remote machines. Offline it acts immediately.
	 */
	void DestroyOwnerAfterCrumbs();
	void TearOffOwnerAfterCrumbs();
	/** Control side: send the pending crumbs now instead of at the end of the frame. */
	void FlushCrumbsNow();

	/** Appends a crumb to this frame's outgoing batch (control side only). Returns its seq, 0 when not sent. */
	uint32 EmitCrumb(ECapabilityCrumbKind Kind, const UBaseCapability* Capability, FName Name, FGameplayTag Tag, const FInstancedStruct& Payload);

	UPROPERTY(EditDefaultsOnly, Category = "Capability")
	TArray<TSubclassOf<UBaseCapability>> DefaultCapabilities;

	UPROPERTY(EditDefaultsOnly, Instanced, Category = "Capability")
	TArray<TObjectPtr<UBaseCapability>> InstancedCapabilities;

	/**
	 * Capabilities the native parent composes that this Blueprint leaves out on purpose. BeginPlay warns (outside
	 * Shipping) about every other native capability a Blueprint's saved arrays miss (see CapabilityComposition).
	 */
	UPROPERTY(EditDefaultsOnly, AdvancedDisplay, Category = "Capability")
	TArray<TSubclassOf<UBaseCapability>> OmittedNativeCapabilities;

	/** How far the server trusts a client that controls this actor; Default follows capabilities.Net.Trusted. */
	UPROPERTY(EditDefaultsOnly, Category = "Capability|Network")
	ECapabilityNetTrust NetTrust = ECapabilityNetTrust::Default;

#if WITH_DEV_AUTOMATION_TESTS
	/** Tests only: this authority component (offline world) acts as a networked server; a remote player (or null: the server) controls it. */
	void TestActAsServerFor(APlayerState* RemotePlayer);
	/** Tests only: a batch from that remote control side, as ServerCrumbs delivers it (RPC sender check skipped). */
	void TestReceiveFromControlClient(const FCapabilityCrumbBatch& Batch);
	/** Tests only: relays the server sent since the last call. */
	TArray<FCapabilityCrumbBatch> TestTakeRelays();
	/** Tests only: seqs the control side was told to undo since the last call. */
	TArray<uint32> TestTakeUndoNotices();
	int32 TestNumNetInstigators() const { return NetInstigators.Num(); }
	int32 TestNumServerBlockKeys() const { return ServerBlockKeys.Num(); }
#endif

protected:
	UFUNCTION(Server, Reliable)
	void ServerCrumbs(const FCapabilityCrumbBatch& Batch);

	UFUNCTION(NetMulticast, Reliable)
	void MulticastCrumbs(const FCapabilityCrumbBatch& Batch);

	/** The server's desired server-owned blocks for a control epoch; the control side reconciles to it. */
	UFUNCTION(Client, Reliable)
	void ClientServerBlocks(uint16 Epoch, const TArray<FCapabilityNetBlock>& Desired, const TArray<FName>& ServerKeys);

	/** The server refused a crumb of this control epoch: undo it locally (it was never relayed). */
	UFUNCTION(Client, Reliable)
	void ClientCrumbRejected(uint16 Epoch, uint32 Seq, ECapabilityCrumbKind Kind, uint32 CapabilityId, FGameplayTag Tag, FName Key);

	/**
	 * The server could not decode an indexed batch of this control epoch (its composition differs, beyond the grace
	 * window): send full ids for a while and publish the crumb state again.
	 */
	UFUNCTION(Client, Reliable)
	void ClientCompositionMismatch(uint16 Epoch);

	UFUNCTION()
	void OnRep_Snapshot();

	UFUNCTION()
	void OnRep_ControlState(const FCapabilityControlState& Previous);

	UFUNCTION()
	void OnPawnControllerChanged(APawn* Pawn, AController* OldController, AController* NewController);

private:
	UBaseCapability* AcceptCapability(UBaseCapability* Candidate, bool bWarnOnDuplicate);
	bool ValidateSoleComponent();
	void RegisterAcceptedCapabilities();
	void PruneStaleClaims();
	bool HasAnyClaims() const { return !Claims.IsEmpty(); }
	void RemoveClaimsBy(UObject* Instigator);
	/** Both active-tag delegates; the dynamic one only when bound (no reflection cost otherwise). */
	void BroadcastActiveTagChanged(FGameplayTag Tag, bool bActive);
	bool ValidateClaim(FGameplayTag Tag, UObject* Instigator, const TCHAR* ClaimKind) const;
	/** Every capability back on the schedule (control moved, went offline): each re-evaluates where it decides. */
	void WakeAllCapabilities();
	/** System, every frame: a control flip noticed without a control-state change (late player state) wakes sleepers. */
	void WakeIfControlFlipped();
	/** Wake sources (0.6.6): the capabilities that declared a tag, rebuilt from them when marked dirty. */
	void RebuildWakeIndex();
	/** A published tag started or stopped: its sleepers decide in their soonest slot. Free without wake sources. */
	void WakeOnTagEdge(FGameplayTag Tag);
	/** UCapabilityInputComponent::RecordStarted: capabilities that wake on this input decide in the edge's frame. */
	void WakeOnInputEdge(FGameplayTag InputTag, uint64 EdgeSerial);

	// Network internals (driven by UCapabilitySystem).
	/** The batch is the RPC's own parameter (or a stored copy): decoded and normalized in place, crumbs moved out. */
	void ReceiveBatch(FCapabilityCrumbBatch& Batch, bool bFromRelay);
	void ReceiveOnServer(FCapabilityCrumbBatch& Batch);
	/** Server: validate one client crumb against the current state, then apply it and add it to Relay, or reject it. */
	void ServerAcceptCrumb(FCapabilityCrumb&& Crumb, FCapabilityCrumbBatch& Relay, const FCapabilityServerLimits& Limits);
	/** Control side: every crumb capability's state (and its own net blocks) again, so the server and observers converge. */
	void PublishCrumbState(bool bWithNetBlocks);
	/** Server: keeps the actor awake while a client decides (game code may set dormancy at any time). */
	void KeepAwakeForClientControl();
	/** Net log only (no lookups when the log is off). */
	void LogCrumb(const TCHAR* Event, const FCapabilityCrumb& Crumb, int32 EpochOverride = -1) const;
	/** Drops the instigator (and on the server the key) once no network block uses the key any more. */
	void ReleaseNetKeyIfUnused(FName Key);
	/** Server: a block of the desired server-owned set matches one of the capability's tags or their parents. */
	bool IsBlockedByServerBlocks(const UBaseCapability& Capability) const;
	void SendRelay(FCapabilityCrumbBatch& Relay);
	/** Net log only: counts the wire size of an outgoing batch (and its relay fan-out). */
	void NoteWireBatch(const FCapabilityCrumbBatch& Batch, bool bRelay);
	void ApplyDueCrumbs();
	/** Applies every queued crumb now (control change, EndPlay, tear-off). */
	void ApplyAllIncoming();
	void ApplyCrumb(const FCapabilityCrumb& Crumb);
	void FlushOutgoing(bool bForce = false);
	void ApplyNetBlock(FGameplayTag Tag, FName Key, bool bBlock);
	UObject* GetNetInstigator(FName Key);
	void RebuildServerSnapshot();
	/** Server: the snapshot's active set or blocks changed (otherwise only its seq is rewritten). */
	void MarkSnapshotStateDirty() { bSnapshotDirty = true; bSnapshotStateDirty = true; }
	void ResetPlayback(uint16 NewEpoch);
	/** Remote side: bring crumb state to the snapshot (first receipt, or after a detected gap in the relay stream). */
	void ApplySnapshotState(bool bFirst);
	void TryResync();
	/** Authority: resolves the control player and starts a new epoch when it changed (possession, SetControlPlayer). */
	void RefreshControl();
	APlayerState* ResolveControlPlayer() const;
	bool ComputeHasControl() const;
	void OnControlChanged();
	void SendServerBlocks();
	void TryApplyServerBlocks();
	void ReconcileServerBlocks(const TArray<FCapabilityNetBlock>& Desired, const TArray<FName>& ServerKeys);
	/** Tear-off: from now on every machine decides locally. */
	void GoOffline();
	/** End of frame (system): deferred Destroy/TearOff requested by the *AfterCrumbs calls. */
	void RunDeferredOwnerActions();
	void CheckTearOff();
	void LogState() const;
	/** Epoch whose clock and queue this machine plays: the control epoch on the server, the playback epoch on clients. */
	uint16 GetPlayedEpoch() const;

	/** Crumb capabilities sorted by net id: the index is the compact wire id, the hash names the composition. */
	void RebuildCrumbTable();
	UBaseCapability* FindCrumbCapability(uint32 NetId) const;
	/** Sending: composition hash and wire ids (full ids for a few seconds after this machine's composition changed). */
	void EncodeWire(FCapabilityCrumbBatch& Batch) const;
	/** Receiving: resolves wire ids; false when an indexed batch comes from another composition (it is dropped). */
	bool DecodeWire(FCapabilityCrumbBatch& Batch);

	// Read by the schedule for every awake capability (0.6.4): the flags and the claims' generation counters sit together.
	bool bEndingPlay = false;
	bool bNetworked = false;
	bool bRegistered = false;
	bool bBeganPlay = false;
	// Wake index state (0.6.6), in the padding before Claims: a tag edge reads them on a line it touches anyway.
	/** Composition or a capability's wake sources changed: rebuild before the next edge. */
	bool bWakeIndexDirty = true;
	bool bHasTagWakes = false;
	bool bHasInputWakes = false;
	/** Blockers and published tags (weak instigators: no GC references needed). */
	FCapabilityTagClaims Claims;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UBaseCapability>> Capabilities;

	/** Crumb capabilities by net id (rebuilt with the composition; Capabilities keeps them alive). */
	TArray<UBaseCapability*> CrumbTable;
	uint16 CompositionHash = 0;
	bool bCrumbTableBuilt = false;
	/** BeginPlay adds the default capabilities: the table is built once at its end (no composition change). */
	bool bInBeginPlay = false;
	/**
	 * Set by UCapabilitySystem::RegisterComponent (0.6.7): the frame offset its dozing capabilities poll on. Read only when
	 * capabilities merge into the schedule, so it sits in cold padding, not beside the flags the schedule reads.
	 */
	uint8 SchedulePhase = 0;
	/** FPlatformTime of the last composition-mismatch error and notice to the control client (throttling). */
	double CompositionMismatchLogTime = -1.0e9;
	double CompositionMismatchNoticeTime = -1.0e9;
	/** FPlatformTime of the last composition change after the first build (compact ids pause for a grace period). */
	double CompositionChangedTime = -1.0e9;
	/** The composition before the last change, kept for CompositionGrace: senders that have not caught up still decode. */
	uint16 PreviousCompositionHash = 0;
	TArray<uint32> PreviousCrumbIds;
	double PreviousCompositionUntil = -1.0e9;

	/** HasControl() the sleepers were last evaluated against. */
	bool bScheduleControl = true;

	UPROPERTY(Transient)
	TObjectPtr<UCapabilitySystem> CapabilitySystem;

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UCapabilityNetInstigator>> NetInstigators;

	/** Server-side explicit control override (shared objects); null = derive from the owning pawn, else server. */
	UPROPERTY(Transient)
	TObjectPtr<APlayerState> ControlPlayer;

	UPROPERTY(ReplicatedUsing = OnRep_ControlState)
	FCapabilityControlState ControlState;

	/** Replicated only in a channel's initial bunch (COND_InitialOnly); rebuilt by the server before every relay. */
	UPROPERTY(ReplicatedUsing = OnRep_Snapshot)
	FCapabilityNetSnapshot Snapshot;

	// Tick-order links maintained by UCapabilitySystem (PrePhysics phase: after the local controller, before movement).
	TWeakObjectPtr<AController> PrereqController;
	/** The local controller this component counts in the system's PrePhysics prerequisites (null key: none). */
	FObjectKey PrereqControllerHeld;
	TWeakObjectPtr<UActorComponent> PrereqMovement;
	/** Owner component count at the last movement search; INDEX_NONE = never searched. */
	int32 PrereqSearchedComponents = INDEX_NONE;

	FObjectKey LastResolvedControl;
	mutable uint64 ControlCacheSerial = 0;
	mutable bool bControlCache = false;
	bool bHadControl = false;
	bool bSnapshotDirty = false;
	bool bSnapshotStateDirty = true;
	uint32 SnapshotSeq = 0;
	/** Server: admission, validation and relay position of the trail (LastRelayedSeq also for server control). */
	FCapabilityServerRelay ServerRelay;
	TArray<FCapabilityCrumb> Outgoing;
	double LastFlushTime = 0.0;
	TArray<FCapabilityCrumbBatch> PreBeginPlayBatches;
	/** Received crumbs not applied yet and the applied position (server: its jitter buffer; clients: the relay stream). */
	FCapabilityPlayback Playback;
	FCapabilityClockEstimator Clock;
	TArray<FCapabilityNetBlock> ActiveNetBlocks;
	/** Control side: seq of the latest Block/Unblock crumb per (tag, key) this epoch; a late rejection undoes only that one. */
	TMap<TPair<FGameplayTag, FName>, uint32> NetBlockLastSeq;
	uint32 NextSeq = 1;
	/** Epoch the pending Outgoing crumbs were emitted under (for logging drops on an epoch change). */
	uint16 PreviousSendEpoch = 0;

	// Server-owned blocks (server: desired set and the keys still in use; client: the latest set received).
	TArray<FCapabilityNetBlock> ServerBlocksDesired;
	TArray<FName> ServerBlockKeys;
	uint16 PendingServerBlocksEpoch = 0;
	bool bPendingServerBlocks = false;

	/** Control client: crumbs held because the actor has no channel here (see FlushOutgoing). */
	bool bHeldNoChannel = false;
	/** Control client: held crumbs were dropped (too many): publish the full state once the channel is back. */
	bool bRepublishPending = false;
	bool bHoldWarned = false;
	double HeldSince = 0.0;

	bool bSnapshotApplied = false;
	bool bSnapshotPendingApply = false;
	bool bStartedRemote = false;
	bool bDestroyAfterCrumbs = false;
	/** Server: dormancy suspended while a client has control (a dormant channel cannot carry its server RPCs). */
	bool bForcedAwake = false;
	TEnumAsByte<ENetDormancy> DormancyBeforeClientControl = DORM_Awake;
	bool bTearOffAfterCrumbs = false;
	FCapabilityNetStats NetStats;

	/** One declared wake source: the capability decides when this tag has an edge (BaseCapability WakeTags/WakeInputTags). */
	struct FWakeEntry
	{
		FGameplayTag Tag;
		UBaseCapability* Capability = nullptr; // kept alive by Capabilities; the index is rebuilt after every change
	};
	TArray<FWakeEntry> TagWakes;
	TArray<FWakeEntry> InputWakes;

#if WITH_DEV_AUTOMATION_TESTS
	bool bTestRemoteControl = false;
	TArray<FCapabilityCrumbBatch> TestRelays;
	TArray<uint32> TestUndoNotices;
#endif


	friend class UCapabilitySystem;
	friend class UBaseCapability;
	friend class UCapabilityInputComponent;
	friend class FCapabilityComponentServerState;
};
