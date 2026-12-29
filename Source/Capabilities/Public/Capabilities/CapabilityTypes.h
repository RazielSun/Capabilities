// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Object.h"

#include "CapabilityTypes.generated.h"

CAPABILITIES_API DECLARE_LOG_CATEGORY_EXTERN(LogCapabilities, Log, All);

class APlayerState;

UENUM(BlueprintType)
enum class ECapabilityTickGroup : uint8
{
	Input = 0,
	BeforeMovement = 10,
	Movement = 20,
	ActionMovement = 30,
	LastMovement = 40,
	Gameplay = 50,
	AfterGameplay = 60,
};

/**
 * Frame phase a tick group runs in.
 * PrePhysics: after local PlayerControllers (input), before the owner's movement component.
 * PostPhysics: after movement and physics. LateUpdate: TG_PostUpdateWork, after cameras.
 */
enum class ECapabilityPhase : uint8
{
	PrePhysics,
	PostPhysics,
	LateUpdate,
	Num
};

CAPABILITIES_API ECapabilityPhase GetCapabilityPhase(ECapabilityTickGroup Group);

/** Where a capability may decide, and how its activation reaches other machines. */
UENUM(BlueprintType)
enum class ECapabilityNetMode : uint8
{
	/** Every machine evaluates ShouldActivate on its own (cosmetics, deterministic logic). */
	Local,
	/** Exists only on the control side of the actor (input reading, own camera). */
	ControlOnly,
	/** The control side decides; every other machine replays activation, deactivation and events from the crumb trail. */
	Crumb,
	/** Only where the actor has authority (progression, economy). */
	AuthorityOnly,
};

/**
 * How far the server trusts a client control side (see README "Trust modes"). Both modes keep the hygiene checks:
 * crumb order, control time, rates, batch and key sizes, payload references, the capability's ValidateCrumb.
 */
UENUM(BlueprintType)
enum class ECapabilityNetTrust : uint8
{
	/** capabilities.Net.Trusted (0 = Validated, the default). */
	Default,
	/** The server also refuses activations its own network blocks forbid and events of inactive capabilities. */
	Validated,
	/** Co-op: the control side's decisions are taken as they come (only the hygiene checks). */
	Trusted,
};

/** Parameters the control side attaches to an activation; remote sides receive the same copy. */
USTRUCT(BlueprintType)
struct CAPABILITIES_API FCapabilityActivationParams
{
	GENERATED_BODY()

	UPROPERTY()
	FInstancedStruct Payload;

	/** Control-side time of the decision (real seconds, FPlatformTime, on the control machine). */
	double ControlTime = 0.0;

	/** True when the activation was replayed from a crumb rather than decided here. */
	bool bReplayed = false;
};

USTRUCT(BlueprintType)
struct CAPABILITIES_API FCapabilityDeactivationParams
{
	GENERATED_BODY()

	UPROPERTY()
	FInstancedStruct Payload;

	double ControlTime = 0.0;
	bool bReplayed = false;
	/** Set when the capability stopped because a blocker matched it (bDeactivateWhenBlocked). */
	bool bBlocked = false;
	/** Set when the capability stopped because its activation requirements were lost (bDeactivateWhenRequirementsLost). */
	bool bRequirementsLost = false;
	/** Control side only: the server rejected this activation, so it is undone locally (nothing was relayed). */
	bool bRejected = false;
};

UENUM()
enum class ECapabilityCrumbKind : uint8
{
	Activate,
	Deactivate,
	Event,
	Block,
	Unblock,
};

/** One ordered entry of an actor's crumb trail. */
USTRUCT()
struct CAPABILITIES_API FCapabilityCrumb
{
	GENERATED_BODY()

	/** Monotonic per (actor, control epoch). Gaps are allowed (server-rejected crumbs). */
	UPROPERTY()
	uint32 Seq = 0;

	/** Stable capability id (CRC of the class path); 0 for component-level crumbs (blocks). */
	UPROPERTY()
	uint32 CapabilityId = 0;

	UPROPERTY()
	double ControlTime = 0.0;

	UPROPERTY()
	ECapabilityCrumbKind Kind = ECapabilityCrumbKind::Activate;

	/** Event name, or the net instigator key of a block. */
	UPROPERTY()
	FName Name;

	UPROPERTY()
	FGameplayTag Tag;

	UPROPERTY()
	FInstancedStruct Payload;

	/** Control-side wall clock (FPlatformTime::Seconds) for local multi-process latency measurement; not sent. */
	double SendWallTime = 0.0;

	/**
	 * Wire id of the capability in an indexed batch: its index in the component's crumb table + 1 (0 = none). Filled by
	 * the sending component, resolved back to CapabilityId by the receiving one; not used in memory otherwise.
	 */
	uint16 WireIndex = 0;

	/** Received only: the wire carried a name this process refused to create (see CapabilityWire::ResolveName). */
	bool bWireNameRefused = false;
};

/** Highest valid crumb kind; anything above it is rejected by the server. */
constexpr uint8 CapabilityCrumbKindMax = static_cast<uint8>(ECapabilityCrumbKind::Unblock);

USTRUCT()
struct CAPABILITIES_API FCapabilityCrumbBatch
{
	GENERATED_BODY()

	UPROPERTY()
	uint16 Epoch = 0;

	/** Server relays: seq of the last crumb the server relayed in this epoch before this batch (0 = none). Gap detection. */
	UPROPERTY()
	uint32 PrevSeq = 0;

	/** Sender's composition hash (its crumb capabilities). An indexed batch is only valid for the same composition. */
	UPROPERTY()
	uint16 CompositionHash = 0;

	/** Capabilities travel as WireIndex (compact) instead of the 32-bit CapabilityId. */
	UPROPERTY()
	bool bIndexed = false;

	UPROPERTY()
	TArray<FCapabilityCrumb> Crumbs;

	/**
	 * Compact batch format (CapabilityWire.cpp): sequential seqs cost a bit, control times are 0.1 ms offsets from the
	 * first crumb, event names repeated within the batch are back references.
	 */
	bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);

	/**
	 * Bits this batch takes on the wire; a payload's struct type is counted as 16 bits (a net GUID once exported).
	 * Used by the net stats and the wire-size test.
	 */
	int32 MeasureWireBits() const;
	static int32 MeasurePayloadBits(const FInstancedStruct& Payload);
};

template <>
struct TStructOpsTypeTraits<FCapabilityCrumbBatch> : public TStructOpsTypeTraitsBase2<FCapabilityCrumbBatch>
{
	enum { WithNetSerializer = true };
};

USTRUCT()
struct CAPABILITIES_API FCapabilityNetSnapshotEntry
{
	GENERATED_BODY()

	UPROPERTY()
	uint32 CapabilityId = 0;

	UPROPERTY()
	FInstancedStruct Payload;
};

USTRUCT()
struct CAPABILITIES_API FCapabilityNetBlock
{
	GENERATED_BODY()

	UPROPERTY()
	FGameplayTag Tag;

	UPROPERTY()
	FName Key;

	bool operator==(const FCapabilityNetBlock& Other) const { return Tag == Other.Tag && Key == Other.Key; }
};

/**
 * Who decides for an actor, replicated as one unit so a client never sees a new control player with an old epoch
 * (or the reverse). Player null = the server decides.
 */
USTRUCT()
struct CAPABILITIES_API FCapabilityControlState
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<APlayerState> Player;

	UPROPERTY()
	uint16 Epoch = 0;
};

/** True when epoch A is newer than epoch B (16-bit wrap-around). */
inline bool IsNewerCapabilityEpoch(uint16 A, uint16 B)
{
	const uint16 Delta = static_cast<uint16>(A - B);
	return Delta != 0 && Delta < 0x8000;
}

/** Server-maintained durable state of an actor's crumb capabilities, for late joiners and relevancy re-entry. */
USTRUCT()
struct CAPABILITIES_API FCapabilityNetSnapshot
{
	GENERATED_BODY()

	/** Non-default from the server's BeginPlay so the initial bunch always carries the snapshot. */
	UPROPERTY()
	bool bValid = false;

	UPROPERTY()
	uint16 Epoch = 0;

	UPROPERTY()
	uint32 LastSeq = 0;

	UPROPERTY()
	TArray<FCapabilityNetSnapshotEntry> Active;

	UPROPERTY()
	TArray<FCapabilityNetBlock> NetBlocks;
};

USTRUCT()
struct CAPABILITIES_API FCapabilityInstigator
{
	GENERATED_BODY()

	FCapabilityInstigator() = default;
	FCapabilityInstigator(UObject* InInstigator)
		: Instigator(InInstigator)
		, InstigatorName(InInstigator ? InInstigator->GetFName() : NAME_None)
	{
	}

	bool operator==(const FCapabilityInstigator& Other) const
	{
		return Instigator == Other.Instigator;
	}

	UPROPERTY(Transient)
	TWeakObjectPtr<UObject> Instigator;

	UPROPERTY(Transient)
	FName InstigatorName = NAME_None;
};

USTRUCT()
struct CAPABILITIES_API FCapabilityTagEntry
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TArray<FCapabilityInstigator> Instigators;
};

/** Running counters of one component's crumb traffic (read by the net log summary and the debug dump). */
struct FCapabilityNetStats
{
	uint32 Sent = 0;
	uint32 Received = 0;
	uint32 Applied = 0;
	uint32 Rejected = 0;
	uint32 DroppedStale = 0;
	uint32 MaxQueue = 0;
	uint32 Reconciled = 0;
	uint32 Resyncs = 0;
	// Wire accounting, filled only while the crumb net log is on (test builds).
	uint32 SentBatches = 0;
	uint64 SentBits = 0;
	/** Server relays: bits times the client connections that had a channel for the actor. */
	uint64 RelayFanoutBits = 0;
	/** Server: times the replicated snapshot changed. */
	uint32 SnapshotUpdates = 0;
	/** Server: crumbs relayed to clients; deactivations of inactive capabilities neither applied nor relayed. */
	uint32 Relayed = 0;
	uint32 Ignored = 0;
	/** Server: rejections the control side was told to undo (ClientCrumbRejected). */
	uint32 RejectNotices = 0;
	/** Indexed batches from another composition that could not be decoded (dropped). */
	uint32 CompositionMismatches = 0;
};

/** Wire format of crumb batches (CapabilityWire.cpp). */
namespace CapabilityWire
{
	/** Format version in every batch header; a batch of another version fails to read (the connection closes). */
	constexpr uint8 Version = 1;
	constexpr int32 VersionBits = 3;
	/** Longest name (characters) a batch may carry. */
	constexpr int32 MaxNameLength = 256;

	/**
	 * A name read from the wire. Names this process already has resolve as they are; new ones are created only within a
	 * process-wide budget (capabilities.Net.MaxWireNames), so a client cannot grow the name table without bound. A
	 * refused name returns NAME_None and sets bOutRefused.
	 */
	CAPABILITIES_API FName ResolveName(FStringView Plain, int32 Number, bool& bOutRefused);
	/** Names created by ResolveName so far in this process. */
	CAPABILITIES_API int32 GetCreatedNames();
}

/** Named stand-in instigator for blocks that travel over the network (keyed by FName, owned by the component). */
UCLASS(Transient)
class CAPABILITIES_API UCapabilityNetInstigator : public UObject
{
	GENERATED_BODY()
};
