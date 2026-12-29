// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Capabilities/CapabilityTypes.h"

/**
 * Plain-data pieces of the crumb trail (no UObject, no engine networking), unit-tested on their own. The component
 * owns them and does the engine side: RPCs, roles, validation, applying crumbs to capabilities.
 */

/**
 * Clock offset of the control machine for each control epoch: local now minus the control-side timestamp. The minimum
 * seen is the one-way delay plus the clock difference; it relaxes slowly upward to follow drift. Each epoch can be a
 * different machine with its own clock, so the newest two epochs are kept (a handover plays the old tail out).
 */
struct CAPABILITIES_API FCapabilityClockEstimator
{
	struct FEstimate
	{
		uint16 Epoch = 0;
		double Offset = 0.0;
		bool bValid = false;
	};

	/** Sample = local now - control time of something just received. */
	void Note(uint16 Epoch, double Sample);
	const FEstimate* Find(uint16 Epoch) const;
	void Reset();

	/** Weight of a slower sample (drift following). Faster samples are taken as they are. */
	static constexpr double RelaxRate = 0.02;

private:
	FEstimate Estimates[2];
};

/** Crumbs waiting to be applied, ordered by seq (callers only push growing seqs). Pops are O(1). */
struct CAPABILITIES_API FCapabilityCrumbQueue
{
	bool IsEmpty() const { return Head >= Items.Num(); }
	int32 Num() const { return Items.Num() - Head; }
	const FCapabilityCrumb& Front() const { return Items[Head]; }
	FCapabilityCrumb PopFront();
	void Push(const FCapabilityCrumb& Crumb);
	void Push(FCapabilityCrumb&& Crumb);
	/** Seq of the last queued crumb, 0 when empty. */
	uint32 LastSeq() const { return IsEmpty() ? 0u : Items.Last().Seq; }
	/** Drops queued crumbs with seq <= Seq (covered by a snapshot). */
	void DropThrough(uint32 Seq);
	/** Moves every queued crumb out, in order. */
	TArray<FCapabilityCrumb> TakeAll();
	void Reset();
	/** Every queued crumb, front first (GC reference collection). */
	template <typename FunctionType>
	void ForEachQueued(FunctionType&& Function)
	{
		for (int32 Index = Head; Index < Items.Num(); ++Index)
		{
			Function(Items[Index]);
		}
	}

private:
	void CompactIfWorthIt();

	TArray<FCapabilityCrumb> Items;
	int32 Head = 0;
};

/**
 * Where this machine is in one actor's trail: the epoch being played, the last applied seq, the queue, and the gap
 * recovery state (crumbs relayed in this epoch that never arrived wait for a snapshot that covers them).
 */
struct CAPABILITIES_API FCapabilityPlayback
{
	uint16 Epoch = 0;
	uint32 LastAppliedSeq = 0;
	FCapabilityCrumbQueue Queue;

	struct FResync
	{
		bool bNeeded = false;
		bool bStallLogged = false;
		uint16 Epoch = 0;
		/** The gap reaches up to this seq: a snapshot of this epoch at or past it repairs it. */
		uint32 Seq = 0;
		double Since = 0.0;
	};
	FResync Resync;
	/** A crumb from too far ahead of the clock estimate was played early (logged once). */
	bool bHoldLimitLogged = false;

	/** A relay batch said crumbs up to PrevSeq were relayed but never reached us. */
	void NoteGap(uint16 GapEpoch, uint32 PrevSeq, double Now);
	/** True once, when a gap stayed unrepaired for StallSeconds (the snapshot only travels when a channel opens). */
	bool TakeResyncStall(double Now, double StallSeconds = 2.0);
	bool SnapshotCoversResync(uint16 SnapshotEpoch, uint32 SnapshotSeq) const;
	void ClearResync()
	{
		Resync.bNeeded = false;
		Resync.Seq = 0;
	}

	/**
	 * Remote side: true while a crumb with this control time waits for its playback time (control time + clock offset
	 * + delay), but never longer than MaxHold: a crumb stamped further ahead plays at once instead of holding the queue.
	 */
	static bool ShouldHold(double ControlTime, double Offset, double Delay, double Now, double MaxHold)
	{
		const double Due = ControlTime + Offset + Delay;
		return Due > Now && Due - Now <= MaxHold;
	}

	/** Highest seq applied or queued. */
	uint32 Have() const { return FMath::Max(LastAppliedSeq, Queue.LastSeq()); }
	/** A new epoch's timeline: position and queue start over; a gap of another epoch no longer matters. */
	void Reset(uint16 NewEpoch);

	struct FEnqueueResult
	{
		int32 Queued = 0;
		int32 Duplicates = 0;
		/** The batch says crumbs after Have() and up to PrevSeq were relayed but never reached us. */
		bool bGap = false;
	};
	/**
	 * Queues a relay batch of the current epoch: crumbs at or below Have() are duplicates (snapshot or a repeat) and
	 * are skipped; OnQueued sees each queued crumb. Takes the crumbs: the relay batch is not needed afterwards.
	 */
	FEnqueueResult Enqueue(TArray<FCapabilityCrumb>&& Crumbs, uint32 PrevSeq, TFunctionRef<void(const FCapabilityCrumb&)> OnQueued);
};
