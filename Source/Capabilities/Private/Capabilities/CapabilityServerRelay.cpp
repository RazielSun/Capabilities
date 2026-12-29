// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityServerRelay.h"

#include "HAL/IConsoleManager.h"

namespace CapabilityRelayCVars
{
	bool bTrusted = false;
	int32 MaxCrumbsPerSecond = 240;
	int32 MaxNetBlocks = 32;
	int32 MaxBatchCrumbs = 64;
	int32 MaxIdleDeactivatesPerSecond = 60;
	int32 MaxSeqJump = 1024;
	int32 MaxKeyLength = 64;
	float TimeTolerance = 0.5f;

	FAutoConsoleVariableRef CVarTrusted(TEXT("capabilities.Net.Trusted"), bTrusted,
		TEXT("Default trust for client control sides. 0 (default) = Validated: the server refuses activations its own network blocks forbid and events of inactive capabilities. 1 = Trusted (co-op): only the hygiene checks (order, time, rates, sizes). A component's NetTrust overrides it."));
	FAutoConsoleVariableRef CVarMaxCrumbsPerSecond(TEXT("capabilities.Net.MaxCrumbsPerSecond"), MaxCrumbsPerSecond,
		TEXT("Server rejects activations, events, blocks and unblocks of one actor above this rate (deactivations of active capabilities always pass)."));
	FAutoConsoleVariableRef CVarMaxNetBlocks(TEXT("capabilities.Net.MaxNetBlocks"), MaxNetBlocks,
		TEXT("Server rejects new network blocks from a control client beyond this many on one actor."));
	FAutoConsoleVariableRef CVarMaxBatchCrumbs(TEXT("capabilities.Net.MaxBatchCrumbs"), MaxBatchCrumbs,
		TEXT("Crumbs per batch: senders split larger flushes, the server drops a client batch above it."));
	FAutoConsoleVariableRef CVarMaxIdleDeactivates(TEXT("capabilities.Net.MaxIdleDeactivatesPerSecond"), MaxIdleDeactivatesPerSecond,
		TEXT("Deactivations of capabilities already inactive on the server (never applied or relayed) one actor may send per second before they are logged as rejected."));
	FAutoConsoleVariableRef CVarMaxSeqJump(TEXT("capabilities.Net.MaxSeqJump"), MaxSeqJump,
		TEXT("Largest forward step between two client crumb seqs the server accepts (an honest control side sends them contiguously)."));
	FAutoConsoleVariableRef CVarMaxKeyLength(TEXT("capabilities.Net.MaxKeyLength"), MaxKeyLength,
		TEXT("Longest network block key (characters) a client may send."));
	FAutoConsoleVariableRef CVarTimeTolerance(TEXT("capabilities.Net.TimeTolerance"), TimeTolerance,
		TEXT("Seconds a client control time may run ahead of the server's clock for that control side; later times are clamped."));
}

// ------------------------------------------------------------------------------------------------ Limits

ECapabilityNetTrust FCapabilityServerLimits::ResolveTrust(ECapabilityNetTrust ComponentTrust)
{
	if (ComponentTrust != ECapabilityNetTrust::Default)
	{
		return ComponentTrust;
	}
	return CapabilityRelayCVars::bTrusted ? ECapabilityNetTrust::Trusted : ECapabilityNetTrust::Validated;
}

FCapabilityServerLimits FCapabilityServerLimits::FromConsole(ECapabilityNetTrust ComponentTrust)
{
	FCapabilityServerLimits Limits;
	Limits.Trust = ResolveTrust(ComponentTrust);
	Limits.MaxCrumbsPerSecond = CapabilityRelayCVars::MaxCrumbsPerSecond;
	Limits.MaxNetBlocks = CapabilityRelayCVars::MaxNetBlocks;
	Limits.MaxBatchCrumbs = FMath::Max(1, CapabilityRelayCVars::MaxBatchCrumbs);
	Limits.MaxIdleDeactivatesPerSecond = CapabilityRelayCVars::MaxIdleDeactivatesPerSecond;
	Limits.MaxSeqJump = static_cast<uint32>(FMath::Max(1, CapabilityRelayCVars::MaxSeqJump));
	Limits.MaxKeyLength = CapabilityRelayCVars::MaxKeyLength;
	Limits.TimeTolerance = FMath::Max(0.0f, CapabilityRelayCVars::TimeTolerance);
	return Limits;
}

// ------------------------------------------------------------------------------------------------ Clock guard

void FCapabilityControlClockGuard::Reset()
{
	*this = FCapabilityControlClockGuard();
}

bool FCapabilityControlClockGuard::Normalize(double& Time, double ServerNow, FStream& Stream, const FCapabilityServerLimits& Limits)
{
	const double In = Time;
	if (!FMath::IsFinite(Time))
	{
		Time = Stream.bHas ? Stream.Last : ServerNow;
	}
	// The anchor follows the fastest sample of the first seconds (the one-way delay plus the clock difference), then
	// stays: a control side can no longer move its clock ahead of real time step by step.
	const double Sample = ServerNow - Time;
	if (!bHasAnchor)
	{
		bHasAnchor = true;
		Anchor = Sample;
		FirstSample = Sample;
		AnchorUntil = ServerNow + Limits.AnchorWindow;
	}
	else if (ServerNow < AnchorUntil && Sample < Anchor)
	{
		Anchor = FMath::Max(Sample, FirstSample - Limits.AnchorSlack);
	}
	const double Upper = ServerNow - Anchor + Limits.TimeTolerance;
	Time = FMath::Min(Time, Upper);
	if (Stream.bHas)
	{
		Time = FMath::Max(Time, Stream.Last);
	}
	Stream.Last = Time;
	Stream.bHas = true;
	return Time == In;
}

// ------------------------------------------------------------------------------------------------ Relay

void FCapabilityServerRelay::ResetEpoch()
{
	LastRelayedSeq = 0;
	LastAdmittedSeq = 0;
	Clock.Reset();
	RejectedActivations.Reset();
	RateWindowStart = -1.0e9;
	RateWindowCount = 0;
	IdleDeactivateCount = 0;
}

bool FCapabilityServerRelay::Admit(FCapabilityCrumb& Crumb, double ServerNow, const FCapabilityServerLimits& Limits)
{
	// Observers drop seq <= what they have as duplicates: a seq going back (or jumping to the top of the range) would
	// make the server apply crumbs nobody else ever plays.
	if (Crumb.Seq <= LastAdmittedSeq || Crumb.Seq - LastAdmittedSeq > Limits.MaxSeqJump)
	{
		return false;
	}
	LastAdmittedSeq = Crumb.Seq;
	Clock.Normalize(Crumb.ControlTime, ServerNow, Clock.Crumbs, Limits);
	return true;
}

int32 FCapabilityServerRelay::AdmitBatch(TArray<FCapabilityCrumb>& Crumbs, double ServerNow, const FCapabilityServerLimits& Limits,
	TFunctionRef<void(const FCapabilityCrumb&, bool)> OnCrumb)
{
	int32 Admitted = 0;
	for (int32 Index = 0; Index < Crumbs.Num(); ++Index)
	{
		FCapabilityCrumb& Crumb = Crumbs[Index];
		const bool bAdmitted = Admit(Crumb, ServerNow, Limits);
		OnCrumb(Crumb, bAdmitted);
		if (!bAdmitted)
		{
			continue;
		}
		if (Admitted != Index)
		{
			Crumbs[Admitted] = MoveTemp(Crumb);
		}
		++Admitted;
	}
	Crumbs.SetNum(Admitted, EAllowShrinking::No);
	return Admitted;
}

void FCapabilityServerRelay::RollRateWindow(double Now)
{
	if (Now - RateWindowStart >= 1.0)
	{
		RateWindowStart = Now;
		RateWindowCount = 0;
		IdleDeactivateCount = 0;
	}
}

FCapabilityCrumbDecision FCapabilityServerRelay::Validate(const FCapabilityCrumb& Crumb, const ICapabilityServerState& State, double Now,
	const FCapabilityServerLimits& Limits)
{
	auto Reject = [](bool bUndo, const TCHAR* Reason) {
		FCapabilityCrumbDecision Decision;
		Decision.Verdict = ECapabilityCrumbVerdict::Reject;
		Decision.bUndo = bUndo;
		Decision.Reason = Reason;
		return Decision;
	};
	RollRateWindow(Now);
	if (static_cast<uint8>(Crumb.Kind) > CapabilityCrumbKindMax)
	{
		return Reject(false, TEXT("reject"));
	}
	const bool bCapabilityKind = Crumb.Kind == ECapabilityCrumbKind::Activate || Crumb.Kind == ECapabilityCrumbKind::Deactivate ||
		Crumb.Kind == ECapabilityCrumbKind::Event;
	const bool bUndoable = Crumb.Kind == ECapabilityCrumbKind::Activate || Crumb.Kind == ECapabilityCrumbKind::Block;
	const ICapabilityServerState::FCapability Capability = bCapabilityKind ? State.Describe(Crumb.CapabilityId) : ICapabilityServerState::FCapability();
	if (bCapabilityKind && (!Capability.bFound || !Capability.bCrumb))
	{
		// Only crumb capabilities travel; anything else is a composition mismatch or a forged id.
		FCapabilityCrumbDecision Unknown = Reject(bUndoable, TEXT("reject"));
		Unknown.bUnknownCapability = true;
		return Unknown;
	}
	if (Crumb.bWireNameRefused)
	{
		return Reject(bUndoable, TEXT("reject-name")); // a name this process refused to create (wire name budget)
	}
	const FCapabilityNetBlock Block{Crumb.Tag, Crumb.Name};
	if (!bCapabilityKind && (!Crumb.Tag.IsValid() || Crumb.Name.IsNone()))
	{
		return Reject(bUndoable, TEXT("reject"));
	}
	const UScriptStruct* PayloadType = Crumb.Payload.GetScriptStruct();
	if (PayloadType && PayloadType->RefLink && !Capability.bAllowsObjectReferences)
	{
		return Reject(bUndoable, TEXT("reject")); // object references in a client payload resolve to whatever the client names
	}

	const bool bValidated = Limits.Trust == ECapabilityNetTrust::Validated;
	switch (Crumb.Kind)
	{
	case ECapabilityCrumbKind::Deactivate:
		if (Capability.bActive || Crumb.Seq <= static_cast<uint32>(State.NumCrumbCapabilities()))
		{
			// Stopping an active capability is never refused or rate limited (each needs an accepted activation). The first
			// crumbs of an epoch are the new control side's published state: relayed even when nothing changes here.
			FCapabilityCrumbDecision Decision;
			Decision.Reason = TEXT("apply");
			return Decision;
		}
		{
			FCapabilityCrumbDecision Decision;
			Decision.Verdict = ++IdleDeactivateCount > Limits.MaxIdleDeactivatesPerSecond ? ECapabilityCrumbVerdict::Reject : ECapabilityCrumbVerdict::Ignore;
			Decision.Reason = Decision.Verdict == ECapabilityCrumbVerdict::Ignore ? TEXT("ignore-idle") : TEXT("reject-rate");
			return Decision;
		}
	case ECapabilityCrumbKind::Unblock:
		if (!State.HasNetBlock(Block))
		{
			// Nothing to lift: never touches instigators or names, and the control side has nothing to restore.
			return Reject(false, TEXT("reject-unknown"));
		}
		if (State.IsServerKey(Crumb.Name) && State.IsServerBlockDesired(Block))
		{
			return Reject(true, TEXT("reject")); // the control side cannot lift a block the server owns
		}
		break;
	case ECapabilityCrumbKind::Block:
		if (static_cast<int32>(Crumb.Name.GetStringLength()) > Limits.MaxKeyLength)
		{
			return Reject(true, TEXT("reject"));
		}
		if (State.IsServerKey(Crumb.Name) && !State.IsServerBlockDesired(Block))
		{
			return Reject(true, TEXT("reject"));
		}
		if (!State.HasNetBlock(Block) && State.NumNetBlocks() >= Limits.MaxNetBlocks)
		{
			return Reject(true, TEXT("reject")); // unbounded keys would grow instigator objects and the snapshot
		}
		break;
	case ECapabilityCrumbKind::Activate:
		if (bValidated && State.IsBlockedByServer(Crumb.CapabilityId))
		{
			// The server's own blocks reach the control side a round trip later (and only if it applies them): an
			// activation they forbid is refused here instead of slipping through on every machine.
			return Reject(true, TEXT("reject-blocked"));
		}
		break;
	case ECapabilityCrumbKind::Event:
		if (RejectedActivations.Contains(Crumb.CapabilityId))
		{
			return Reject(false, TEXT("reject"));
		}
		if (bValidated && !Capability.bActive && !Capability.bAllowsInactiveEvents)
		{
			return Reject(false, TEXT("reject-inactive"));
		}
		break;
	default:
		break;
	}
	if (++RateWindowCount > Limits.MaxCrumbsPerSecond)
	{
		return Reject(bUndoable || Crumb.Kind == ECapabilityCrumbKind::Unblock, TEXT("reject-rate"));
	}
	if (!State.ValidateCrumb(Crumb))
	{
		return Reject(bUndoable || Crumb.Kind == ECapabilityCrumbKind::Unblock, TEXT("reject"));
	}
	FCapabilityCrumbDecision Decision;
	Decision.Reason = TEXT("apply");
	return Decision;
}

void FCapabilityServerRelay::NoteDecision(const FCapabilityCrumb& Crumb, const FCapabilityCrumbDecision& Decision)
{
	if (Crumb.Kind != ECapabilityCrumbKind::Activate)
	{
		return;
	}
	if (Decision.Verdict == ECapabilityCrumbVerdict::Accept)
	{
		RejectedActivations.Remove(Crumb.CapabilityId);
	}
	else if (Decision.Verdict == ECapabilityCrumbVerdict::Reject && !Decision.bUnknownCapability)
	{
		// Bounded by the composition: unknown ids never enter the set.
		RejectedActivations.Add(Crumb.CapabilityId);
	}
}
