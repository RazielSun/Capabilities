// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityCrumbTrail.h"

// ------------------------------------------------------------------------------------------------ Clock

void FCapabilityClockEstimator::Note(uint16 Epoch, double Sample)
{
	if (!FMath::IsFinite(Sample))
	{
		return;
	}
	FEstimate* Estimate = const_cast<FEstimate*>(Find(Epoch));
	if (!Estimate)
	{
		// Replace a free slot, else the older epoch.
		Estimate = !Estimates[0].bValid ? &Estimates[0] : !Estimates[1].bValid ? &Estimates[1]
			: (IsNewerCapabilityEpoch(Estimates[0].Epoch, Estimates[1].Epoch) ? &Estimates[1] : &Estimates[0]);
		Estimate->Epoch = Epoch;
		Estimate->Offset = Sample;
		Estimate->bValid = true;
		return;
	}
	if (Sample < Estimate->Offset)
	{
		Estimate->Offset = Sample; // a faster packet: the minimum one-way delay plus clock difference
	}
	else
	{
		Estimate->Offset += (Sample - Estimate->Offset) * RelaxRate; // follow drift and route changes slowly
	}
}

const FCapabilityClockEstimator::FEstimate* FCapabilityClockEstimator::Find(uint16 Epoch) const
{
	for (const FEstimate& Estimate : Estimates)
	{
		if (Estimate.bValid && Estimate.Epoch == Epoch)
		{
			return &Estimate;
		}
	}
	return nullptr;
}

void FCapabilityClockEstimator::Reset()
{
	Estimates[0] = FEstimate();
	Estimates[1] = FEstimate();
}

// ------------------------------------------------------------------------------------------------ Queue

FCapabilityCrumb FCapabilityCrumbQueue::PopFront()
{
	check(!IsEmpty());
	FCapabilityCrumb Crumb = MoveTemp(Items[Head]);
	++Head;
	CompactIfWorthIt();
	return Crumb;
}

void FCapabilityCrumbQueue::Push(const FCapabilityCrumb& Crumb)
{
	ensureMsgf(IsEmpty() || Crumb.Seq > Items.Last().Seq, TEXT("Crumb queue expects growing seqs (%u after %u)."), Crumb.Seq, LastSeq());
	Items.Add(Crumb);
}

void FCapabilityCrumbQueue::Push(FCapabilityCrumb&& Crumb)
{
	ensureMsgf(IsEmpty() || Crumb.Seq > Items.Last().Seq, TEXT("Crumb queue expects growing seqs (%u after %u)."), Crumb.Seq, LastSeq());
	Items.Add(MoveTemp(Crumb));
}

void FCapabilityCrumbQueue::DropThrough(uint32 Seq)
{
	while (!IsEmpty() && Items[Head].Seq <= Seq)
	{
		++Head;
	}
	CompactIfWorthIt();
}

TArray<FCapabilityCrumb> FCapabilityCrumbQueue::TakeAll()
{
	if (Head > 0)
	{
		Items.RemoveAt(0, Head, EAllowShrinking::No);
	}
	Head = 0;
	TArray<FCapabilityCrumb> Out = MoveTemp(Items);
	Items.Reset();
	return Out;
}

void FCapabilityCrumbQueue::Reset()
{
	Items.Reset();
	Head = 0;
}

void FCapabilityCrumbQueue::CompactIfWorthIt()
{
	if (Head == Items.Num())
	{
		Items.Reset(); // drained: keep the allocation, start over
		Head = 0;
	}
	else if (Head >= 32 && Head * 2 >= Items.Num())
	{
		Items.RemoveAt(0, Head, EAllowShrinking::No); // amortized: the live part is at most the dropped part
		Head = 0;
	}
}

// ------------------------------------------------------------------------------------------------ Playback

void FCapabilityPlayback::Reset(uint16 NewEpoch)
{
	Epoch = NewEpoch;
	LastAppliedSeq = 0;
	Queue.Reset();
	if (Resync.bNeeded && Resync.Epoch != NewEpoch)
	{
		ClearResync();
	}
}

void FCapabilityPlayback::NoteGap(uint16 GapEpoch, uint32 PrevSeq, double Now)
{
	if (!Resync.bNeeded)
	{
		Resync.Since = Now;
		Resync.bStallLogged = false;
	}
	Resync.bNeeded = true;
	Resync.Epoch = GapEpoch;
	Resync.Seq = FMath::Max(Resync.Seq, PrevSeq);
}

bool FCapabilityPlayback::TakeResyncStall(double Now, double StallSeconds)
{
	if (Resync.bNeeded && !Resync.bStallLogged && Now - Resync.Since > StallSeconds)
	{
		Resync.bStallLogged = true;
		return true;
	}
	return false;
}

bool FCapabilityPlayback::SnapshotCoversResync(uint16 SnapshotEpoch, uint32 SnapshotSeq) const
{
	return (SnapshotEpoch == Resync.Epoch && SnapshotSeq >= Resync.Seq) || IsNewerCapabilityEpoch(SnapshotEpoch, Resync.Epoch);
}

FCapabilityPlayback::FEnqueueResult FCapabilityPlayback::Enqueue(TArray<FCapabilityCrumb>&& Crumbs, uint32 PrevSeq,
	TFunctionRef<void(const FCapabilityCrumb&)> OnQueued)
{
	FEnqueueResult Result;
	Result.bGap = PrevSeq > Have();
	for (FCapabilityCrumb& Crumb : Crumbs)
	{
		if (Crumb.Seq <= Have())
		{
			++Result.Duplicates;
			continue;
		}
		OnQueued(Crumb);
		Queue.Push(MoveTemp(Crumb));
		++Result.Queued;
	}
	Crumbs.Reset();
	return Result;
}
