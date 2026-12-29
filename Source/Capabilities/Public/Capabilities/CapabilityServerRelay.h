// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Capabilities/CapabilityTypes.h"

/**
 * Server side of a client-controlled crumb trail as plain data (no UObject, no engine networking), unit-tested on its
 * own: admission at receipt (batch size, seq order, control time), validation against the actor's state (trust mode,
 * rate limits, net blocks), and the relay position. The component owns one and does the engine side: RPCs, applying
 * crumbs, logging.
 */

/** Limits of the server relay, resolved from the console variables (capabilities.Net.*) and the component's trust. */
struct CAPABILITIES_API FCapabilityServerLimits
{
	ECapabilityNetTrust Trust = ECapabilityNetTrust::Validated;
	/** Crumbs one batch from a client may carry; senders split larger flushes. */
	int32 MaxBatchCrumbs = 64;
	/** Activations, events, blocks and unblocks of one actor per second. */
	int32 MaxCrumbsPerSecond = 240;
	/** Deactivations of capabilities that are not active on the server (nothing to apply or relay) per second. */
	int32 MaxIdleDeactivatesPerSecond = 60;
	/** Largest step between two consecutive client seqs (they are contiguous from an honest control side). */
	uint32 MaxSeqJump = 1024;
	int32 MaxNetBlocks = 32;
	/** Longest network block key (characters) a client may introduce. */
	int32 MaxKeyLength = 64;
	/** How far (seconds) a client control time may run ahead of the server's clock anchor of the epoch. */
	double TimeTolerance = 0.5;
	/** Seconds after the first sample of an epoch during which the clock anchor follows faster samples... */
	double AnchorWindow = 2.0;
	/** ...by at most this much in total (a slow first packet), so no sample can move it far. */
	double AnchorSlack = 0.5;

	/** Current console variables; Default trust resolves through capabilities.Net.Trusted. */
	static FCapabilityServerLimits FromConsole(ECapabilityNetTrust ComponentTrust);
	static ECapabilityNetTrust ResolveTrust(ECapabilityNetTrust ComponentTrust);
};

/** What the relay needs to know about the component it guards (implemented by the component, faked by tests). */
class CAPABILITIES_API ICapabilityServerState
{
public:
	virtual ~ICapabilityServerState() = default;

	struct FCapability
	{
		bool bFound = false;
		bool bCrumb = false;
		bool bActive = false;
		bool bAllowsObjectReferences = false;
		bool bAllowsInactiveEvents = false;
	};
	virtual FCapability Describe(uint32 CapabilityId) const = 0;
	virtual int32 NumCrumbCapabilities() const = 0;
	/** Validated trust: a server-owned block (desired set) matches one of the capability's tags or their parents. */
	virtual bool IsBlockedByServer(uint32 CapabilityId) const = 0;
	virtual bool HasNetBlock(const FCapabilityNetBlock& Block) const = 0;
	virtual int32 NumNetBlocks() const = 0;
	virtual bool IsServerKey(FName Key) const = 0;
	virtual bool IsServerBlockDesired(const FCapabilityNetBlock& Block) const = 0;
	/** The capability's own plausibility check (UBaseCapability::ValidateCrumb). */
	virtual bool ValidateCrumb(const FCapabilityCrumb& Crumb) const = 0;
};

enum class ECapabilityCrumbVerdict : uint8
{
	/** Apply it and relay it. */
	Accept,
	/** Nothing to apply (a deactivation of an inactive capability): neither applied nor relayed. */
	Ignore,
	Reject,
};

struct FCapabilityCrumbDecision
{
	ECapabilityCrumbVerdict Verdict = ECapabilityCrumbVerdict::Accept;
	/** Reject: the control side applied the crumb already and must undo it (ClientCrumbRejected). */
	bool bUndo = false;
	/** Net log event name ("reject", "reject-rate", ...). */
	const TCHAR* Reason = TEXT("");
	/** The crumb names no crumb capability of this composition (a forged or mismatched id): nothing to remember. */
	bool bUnknownCapability = false;
};

/**
 * Control-side clock of one epoch as the server accepts it: times may not run ahead of the server's own clock by more
 * than the tolerance (measured from an anchor taken in the first seconds of the epoch) and never go back. Crumbs and
 * movement samples share the anchor (same machine) and keep their own monotonic position.
 */
struct CAPABILITIES_API FCapabilityControlClockGuard
{
	struct FStream
	{
		double Last = 0.0;
		bool bHas = false;
	};

	void Reset();
	/** Clamps Time in place; returns false when it had to (logging only). */
	bool Normalize(double& Time, double ServerNow, FStream& Stream, const FCapabilityServerLimits& Limits);

	FStream Crumbs;
	FStream Samples;

private:
	/** Server now minus control time of the fastest sample seen within the anchor window (bounded by the slack). */
	double Anchor = 0.0;
	double FirstSample = 0.0;
	double AnchorUntil = 0.0;
	bool bHasAnchor = false;
};

struct CAPABILITIES_API FCapabilityServerRelay
{
	/** A new control epoch (or control back on the server): every per-epoch position and limit starts over. */
	void ResetEpoch();

	/** False: drop the whole batch (more crumbs than a sender ever puts in one). */
	static bool AdmitBatchSize(int32 Num, const FCapabilityServerLimits& Limits) { return Num > 0 && Num <= Limits.MaxBatchCrumbs; }

	/**
	 * Receipt, in batch order: the seq must grow (by at most MaxSeqJump) within the epoch and the control time is
	 * normalized in place. False: out of order, reject the crumb (it never reaches the queue or the relay).
	 */
	bool Admit(FCapabilityCrumb& Crumb, double ServerNow, const FCapabilityServerLimits& Limits);
	/** Admit over a whole batch: refused crumbs are reported (OnRefused) and removed, admitted ones keep their order. */
	int32 AdmitBatch(TArray<FCapabilityCrumb>& Crumbs, double ServerNow, const FCapabilityServerLimits& Limits,
		TFunctionRef<void(const FCapabilityCrumb&, bool /*bAdmitted*/)> OnCrumb);
	/** Rejections the control side must undo: activations and blocks it applied (unblocks only of an existing block). */
	static bool NeedsUndoWhenRefused(const FCapabilityCrumb& Crumb)
	{
		return Crumb.Kind == ECapabilityCrumbKind::Activate || Crumb.Kind == ECapabilityCrumbKind::Block;
	}

	/** Decides one admitted crumb against the actor's current state (validation also counts the rate limits). */
	FCapabilityCrumbDecision Validate(const FCapabilityCrumb& Crumb, const ICapabilityServerState& State, double Now, const FCapabilityServerLimits& Limits);

	/** After Validate: the component applied an accepted crumb (or dropped a rejected one). */
	void NoteDecision(const FCapabilityCrumb& Crumb, const FCapabilityCrumbDecision& Decision);

	/** Seq of the last crumb relayed in this epoch (PrevSeq of the next relay batch). */
	uint32 LastRelayedSeq = 0;
	/** Highest seq admitted in this epoch. */
	uint32 LastAdmittedSeq = 0;
	FCapabilityControlClockGuard Clock;
	/** Capabilities remembered as rejected this epoch (bounded by the composition). */
	int32 NumRejectedActivations() const { return RejectedActivations.Num(); }

private:
	void RollRateWindow(double Now);

	/** Capabilities whose last activation this epoch was rejected (their events are rejected too). */
	TSet<uint32> RejectedActivations;
	double RateWindowStart = -1.0e9;
	int32 RateWindowCount = 0;
	int32 IdleDeactivateCount = 0;
};
