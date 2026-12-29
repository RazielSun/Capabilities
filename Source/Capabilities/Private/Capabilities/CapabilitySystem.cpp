// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilitySystem.h"

#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityNetLog.h"
#include "Capabilities/CapabilityTestHooks.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/MovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace CapabilitySystemCVars
{
	bool bLegacyTickable = false;
	bool bProfileScopes = false;
	float StatsInterval = 5.0f;

	FAutoConsoleVariableRef CVarLegacy(TEXT("capabilities.LegacyTickableSchedule"), bLegacyTickable,
		TEXT("Run the whole schedule once per frame after physics (0.1 behaviour) instead of per-phase tick functions."));
	FAutoConsoleVariableRef CVarProfile(TEXT("capabilities.ProfileScopes"), bProfileScopes,
		TEXT("Emit one Insights CPU scope per capability tick (named after the class)."));
	FAutoConsoleVariableRef CVarStatsInterval(TEXT("capabilities.StatsInterval"), StatsInterval,
		TEXT("Seconds between stats lines in the crumb net log."));
}

namespace
{
	/**
	 * IsValid() for the per-frame sweeps, without its GUObjectArray lookup: the garbage flag is mirrored in the object's
	 * own flags (a line the sweep reads anyway), and an unreachable object is never registered while the schedule runs.
	 */
	FORCEINLINE bool IsLive(const UObject* Object)
	{
		return Object && !Object->HasAnyFlags(RF_MirroredGarbage);
	}

	/**
	 * A dozing slot's poll frame test (0.6.7). Out of line on purpose: inlined, the phase array's pointer slowed the slot
	 * loop's scan over sleeping slots by about 40 % in the request-only benchmarks.
	 */
	FORCENOINLINE bool IsDozePollFrame(const FCapabilityScheduleBlock& Block, int32 Index, uint8 Stride, uint64 FrameSerial)
	{
		return (FrameSerial + Block.Phase[Index]) % Stride == 0;
	}

	bool ScheduleLess(const UBaseCapability& Left, const UBaseCapability& Right)
	{
		if (Left.GetTickGroup() != Right.GetTickGroup())
		{
			return static_cast<uint8>(Left.GetTickGroup()) < static_cast<uint8>(Right.GetTickGroup());
		}
		if (Left.GetTickGroupOrder() != Right.GetTickGroupOrder())
		{
			return Left.GetTickGroupOrder() < Right.GetTickGroupOrder();
		}
		return Left.GetRegisterOrder() < Right.GetRegisterOrder();
	}

	const TCHAR* PhaseName(ECapabilityPhase Phase)
	{
		switch (Phase)
		{
		case ECapabilityPhase::PrePhysics: return TEXT("PrePhysics");
		case ECapabilityPhase::PostPhysics: return TEXT("PostPhysics");
		default: return TEXT("LateUpdate");
		}
	}
}

const TCHAR* GetScheduleSectionName(ECapabilityScheduleSection Section)
{
	switch (Section)
	{
	case ECapabilityScheduleSection::Mutations: return TEXT("Mutations");
	case ECapabilityScheduleSection::ClaimPrune: return TEXT("ClaimPrune");
	case ECapabilityScheduleSection::NetPre: return TEXT("NetPre");
	case ECapabilityScheduleSection::SlotsPrePhysics: return TEXT("SlotsPrePhysics");
	case ECapabilityScheduleSection::SlotsPostPhysics: return TEXT("SlotsPostPhysics");
	case ECapabilityScheduleSection::SlotsLateUpdate: return TEXT("SlotsLateUpdate");
	case ECapabilityScheduleSection::NetPost: return TEXT("NetPost");
	case ECapabilityScheduleSection::Prerequisites: return TEXT("Prerequisites");
	default: return TEXT("?");
	}
}

// ------------------------------------------------------------------------------------------------ Tick function

void FCapabilityPhaseTickFunction::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread,
	const FGraphEventRef& MyCompletionGraphEvent)
{
	if (System && TickType != LEVELTICK_ViewportsOnly && System->UsesPhaseTicks())
	{
		System->TickPhase(Phase, DeltaTime);
	}
}

FString FCapabilityPhaseTickFunction::DiagnosticMessage()
{
	return FString::Printf(TEXT("UCapabilitySystem[%s]"), PhaseName(Phase));
}

FName FCapabilityPhaseTickFunction::DiagnosticContext(bool bDetailed)
{
	return FName(TEXT("CapabilitySystem"));
}

// ------------------------------------------------------------------------------------------------ Subsystem

bool UCapabilitySystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCapabilitySystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UCapabilitySystem::Deinitialize()
{
	for (FCapabilityPhaseTickFunction& PhaseTick : PhaseTicks)
	{
		if (PhaseTick.IsTickFunctionRegistered())
		{
			PhaseTick.UnRegisterTickFunction();
		}
		PhaseTick.System = nullptr;
	}
	bPhaseTicksRegistered = false;
	if (CapabilityNetLog::IsEnabled() && Stats.Frames > 0)
	{
		CapabilityNetLog::LogWorldLine(GetWorld(), FString::Printf(TEXT("ev=final frames=%llu avg_ms=%.4f max_ms=%.4f scheduled=%d"),
			Stats.Frames, Stats.AvgFrameMs, Stats.MaxFrameMs, NumScheduled));
		CapabilityNetLog::Flush();
	}
	Blocks.Empty();
	BlockOrder.Empty();
	BlockByKey.Empty();
	HoledBlocks.Empty();
	NumScheduled = 0;
	PendingAdds.Empty();
	RegisteredComponents.Empty();
	NetComponents.Empty();
	ControllerPrereqRefs.Empty();
	Super::Deinitialize();
}

void UCapabilitySystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	EnsurePhaseTicks();

	// Test hook for packaged multi-process runs: Shipping ignores a map URL on the command line
	// (UE_ALLOW_MAP_OVERRIDE_IN_SHIPPING), so -CapTravel=<url> travels once from the first world.
	static bool bTravelled = false;
	const FString& Url = CapabilityTestHooks::GetTravelUrl();
	if (!bTravelled && GEngine && !Url.IsEmpty())
	{
		bTravelled = true;
		GEngine->SetClientTravel(&InWorld, *Url, TRAVEL_Absolute);
	}
}

void UCapabilitySystem::EnsurePhaseTicks()
{
	UWorld* World = GetWorld();
	if (bPhaseTicksRegistered || !World || !World->PersistentLevel || !World->IsGameWorld())
	{
		return;
	}
	static const ETickingGroup Groups[] = {TG_PrePhysics, TG_PostPhysics, TG_PostUpdateWork};
	for (int32 Index = 0; Index < static_cast<int32>(ECapabilityPhase::Num); ++Index)
	{
		FCapabilityPhaseTickFunction& PhaseTick = PhaseTicks[Index];
		PhaseTick.System = this;
		PhaseTick.Phase = static_cast<ECapabilityPhase>(Index);
		PhaseTick.TickGroup = Groups[Index];
		PhaseTick.EndTickGroup = Groups[Index];
		PhaseTick.bCanEverTick = true;
		PhaseTick.bStartWithTickEnabled = true;
		PhaseTick.bTickEvenWhenPaused = false;
		PhaseTick.bAllowTickOnDedicatedServer = true;
		PhaseTick.bRunOnAnyThread = false;
		PhaseTick.RegisterTickFunction(World->PersistentLevel);
	}
	bPhaseTicksRegistered = true;
}

bool UCapabilitySystem::UsesPhaseTicks() const
{
	return bPhaseTicksRegistered && !CapabilitySystemCVars::bLegacyTickable;
}

void UCapabilitySystem::Tick(float DeltaTime)
{
	if (!UsesPhaseTicks())
	{
		TickCapabilities(DeltaTime);
	}
}

TStatId UCapabilitySystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCapabilitySystem, STATGROUP_Tickables);
}

UCapabilitySystem::FComponentIterationScope::~FComponentIterationScope()
{
	if (--System.ComponentIterationDepth == 0)
	{
		System.FlushDeferredComponentOps();
	}
}

void UCapabilitySystem::ApplyComponentOp(UCapabilityComponent* Component, EComponentOp Op)
{
	if (!Component)
	{
		return;
	}
	if (ComponentIterationDepth > 0)
	{
		DeferredComponentOps.Emplace(Component, Op);
		return;
	}
	switch (Op)
	{
	case EComponentOp::Register:
		RegisteredComponents.Add(Component);
		EnsurePhaseTicks();
		if (bPhaseTicksRegistered)
		{
			// Ordered from its first frame: the LateUpdate refresh alone left the first frame unordered.
			RefreshPrerequisitesOf(*Component);
		}
		break;
	case EComponentOp::RegisterNet:
		NetComponents.Add(Component);
		break;
	case EComponentOp::Unregister:
		RegisteredComponents.Remove(Component);
		if (NetComponents.Remove(Component) > 0)
		{
			AccumulateNetStats(RetiredNetStats, Component->GetNetStats());
		}
		break;
	}
}

void UCapabilitySystem::FlushDeferredComponentOps()
{
	// Ops may queue further ops only through user code, which never runs here.
	TArray<TPair<TObjectPtr<UCapabilityComponent>, EComponentOp>> Ops = MoveTemp(DeferredComponentOps);
	DeferredComponentOps.Reset();
	for (const TPair<TObjectPtr<UCapabilityComponent>, EComponentOp>& Op : Ops)
	{
		ApplyComponentOp(Op.Key, Op.Value);
	}
}

void UCapabilitySystem::RegisterComponent(UCapabilityComponent* Component)
{
	if (Component)
	{
		// Before its capabilities merge (next frame start); a tear-off re-registers without coming here and keeps it.
		Component->SchedulePhase = static_cast<uint8>(NextComponentPhase++);
	}
	ApplyComponentOp(Component, EComponentOp::Register);
}

void UCapabilitySystem::UnregisterComponent(UCapabilityComponent* Component)
{
	if (!Component)
	{
		return;
	}
	if (UActorComponent* Movement = Component->PrereqMovement.Get())
	{
		Movement->PrimaryComponentTick.RemovePrerequisite(this, PhaseTicks[0]);
	}
	if (Component->PrereqControllerHeld != FObjectKey())
	{
		ReleaseControllerPrereq(Component->PrereqControllerHeld);
		Component->PrereqControllerHeld = FObjectKey();
	}
	ApplyComponentOp(Component, EComponentOp::Unregister);
}

void UCapabilitySystem::RegisterNetComponent(UCapabilityComponent* Component)
{
	ApplyComponentOp(Component, EComponentOp::RegisterNet);
}

void UCapabilitySystem::RegisterCapability(UBaseCapability* Capability)
{
	if (!Capability || Capability->bPendingRemoval || Capability->bScheduled || Capability->bQueuedForSchedule)
	{
		return;
	}
	if (Capability->RegisterOrder == 0)
	{
		Capability->RegisterOrder = ++NextRegisterOrder;
	}
	Capability->CachedSystem = this;
	Capability->bQueuedForSchedule = true;
	PendingAdds.Add(Capability);
}

void UCapabilitySystem::UnregisterCapability(UBaseCapability* Capability)
{
	if (!Capability)
	{
		return;
	}
	Capability->bPendingRemoval = true;
	if (!Capability->bScheduled)
	{
		return; // still queued: dropped when the adds merge
	}
	if (!Blocks.IsValidIndex(Capability->ScheduleBlock))
	{
		// Deinitialize already emptied the schedule (a world torn down without EndPlay, unregistered at GC).
		Capability->bScheduled = false;
		return;
	}
	// A hole right away (the slot is skipped like a sleeper, also later in this frame); no array moves while a phase may
	// be iterating it. The block compacts at a frame start once enough holes piled up.
	FCapabilityScheduleBlock& Block = Blocks[Capability->ScheduleBlock];
	const int32 Slot = Capability->ScheduleIndex;
	if (Block.Slots.IsValidIndex(Slot) && Block.Slots[Slot] == Capability)
	{
		Block.Slots[Slot] = nullptr;
		Block.Awake[Slot] = 0;
		if (Block.Holes++ == 0)
		{
			HoledBlocks.Add(Capability->ScheduleBlock);
		}
		--NumScheduled;
	}
	Capability->bScheduled = false;
	Capability->ScheduleBlock = INDEX_NONE;
	Capability->ScheduleIndex = INDEX_NONE;
}

void UCapabilitySystem::FlushPendingMutations()
{
	if (!HoledBlocks.IsEmpty())
	{
		TArray<int32> StillHoled;
		for (const int32 BlockIndex : HoledBlocks)
		{
			FCapabilityScheduleBlock& Block = Blocks[BlockIndex];
			// Amortized O(1) per removal: compact when a quarter of the block (or the whole block) is holes.
			if (Block.Holes * 4 >= Block.Slots.Num() || Block.Holes >= 256)
			{
				CompactBlock(BlockIndex);
			}
			else if (Block.Holes > 0)
			{
				StillHoled.Add(BlockIndex);
			}
		}
		HoledBlocks = MoveTemp(StillHoled);
	}
	MergePendingAdds();
	if (bRangesDirty)
	{
		ComputePhaseRanges();
	}
}

void UCapabilitySystem::CompactBlock(int32 BlockIndex)
{
	FCapabilityScheduleBlock& Block = Blocks[BlockIndex];
	int32 Write = 0;
	for (int32 Read = 0; Read < Block.Slots.Num(); ++Read)
	{
		UBaseCapability* Capability = Block.Slots[Read];
		if (!Capability)
		{
			continue;
		}
		if (Write != Read)
		{
			Block.Slots[Write] = Capability;
			Block.Awake[Write] = Block.Awake[Read];
			Block.Phase[Write] = Block.Phase[Read];
			Capability->ScheduleIndex = Write;
		}
		++Write;
	}
	Block.Slots.SetNum(Write, EAllowShrinking::No);
	Block.Awake.SetNum(Write, EAllowShrinking::No);
	Block.Phase.SetNum(Write, EAllowShrinking::No);
	Block.Holes = 0;
}

int32 UCapabilitySystem::FindOrAddBlock(uint8 Group, int32 Order)
{
	const uint64 Key = (static_cast<uint64>(Group) << 32) | static_cast<uint32>(Order);
	if (const int32* Found = BlockByKey.Find(Key))
	{
		return *Found;
	}
	const int32 BlockIndex = Blocks.AddDefaulted();
	Blocks[BlockIndex].Group = Group;
	Blocks[BlockIndex].Order = Order;
	BlockByKey.Add(Key, BlockIndex);
	// New (group, order) pairs are rare: keep BlockOrder sorted by insertion.
	int32 Position = 0;
	while (Position < BlockOrder.Num())
	{
		const FCapabilityScheduleBlock& Other = Blocks[BlockOrder[Position]];
		if (Other.Group > Group || (Other.Group == Group && Other.Order > Order))
		{
			break;
		}
		++Position;
	}
	BlockOrder.Insert(BlockIndex, Position);
	for (int32 Index = Position; Index < BlockOrder.Num(); ++Index)
	{
		Blocks[BlockOrder[Index]].OrderPosition = Index;
	}
	bRangesDirty = true;
	return BlockIndex;
}

void UCapabilitySystem::MergePendingAdds()
{
	if (PendingAdds.IsEmpty())
	{
		return;
	}
	TArray<TObjectPtr<UBaseCapability>> Adds = MoveTemp(PendingAdds);
	PendingAdds.Reset();
	Adds.RemoveAll([](const TObjectPtr<UBaseCapability>& Capability) {
		if (!IsValid(Capability) || Capability->bPendingRemoval)
		{
			if (Capability)
			{
				Capability->bQueuedForSchedule = false;
			}
			return true;
		}
		return false;
	});
	// Registration order inside a block: newer registrations always come last, so adds append.
	Adds.Sort([](const UBaseCapability& Left, const UBaseCapability& Right) { return Left.GetRegisterOrder() < Right.GetRegisterOrder(); });
	for (UBaseCapability* Capability : Adds)
	{
		Capability->bQueuedForSchedule = false;
		const int32 BlockIndex = FindOrAddBlock(static_cast<uint8>(Capability->GetTickGroup()), Capability->GetTickGroupOrder());
		FCapabilityScheduleBlock& Block = Blocks[BlockIndex];
		Capability->ScheduleBlock = BlockIndex;
		Capability->ScheduleIndex = Block.Slots.Add(Capability);
		Block.Awake.Add(Capability->bSleeping ? 0 : 1);
		Block.Phase.Add(Capability->CapabilityComp ? Capability->CapabilityComp->SchedulePhase : 0);
		Capability->bScheduled = true;
		++NumScheduled;
	}
}

void UCapabilitySystem::ComputePhaseRanges()
{
	constexpr int32 NumPhases = static_cast<int32>(ECapabilityPhase::Num);
	int32 Index = 0;
	for (int32 Phase = 0; Phase < NumPhases; ++Phase)
	{
		PhaseBegin[Phase] = Index;
		while (Index < BlockOrder.Num() &&
			static_cast<int32>(GetCapabilityPhase(static_cast<ECapabilityTickGroup>(Blocks[BlockOrder[Index]].Group))) <= Phase)
		{
			++Index;
		}
	}
	PhaseBegin[NumPhases] = BlockOrder.Num();
	bRangesDirty = false;
}

void UCapabilitySystem::SetScheduleSlotMark(UBaseCapability* Capability, uint8 Mark)
{
	if (!Capability || !Capability->bScheduled || !Blocks.IsValidIndex(Capability->ScheduleBlock))
	{
		return;
	}
	FCapabilityScheduleBlock& Block = Blocks[Capability->ScheduleBlock];
	const int32 Slot = Capability->ScheduleIndex;
	if (Block.Slots.IsValidIndex(Slot) && Block.Slots[Slot] == Capability)
	{
		Block.Awake[Slot] = Mark;
	}
}

uint64 UCapabilitySystem::GetSoonestSerialFor(const UBaseCapability* Capability) const
{
	if (Capability && Capability->bScheduled && Blocks.IsValidIndex(Capability->ScheduleBlock))
	{
		const int32 Position = Blocks[Capability->ScheduleBlock].OrderPosition;
		if (Position > CursorBlock || (Position == CursorBlock && Capability->ScheduleIndex > CursorSlot))
		{
			return FrameSerial; // its slot is still ahead in this frame
		}
	}
	return FrameSerial + 1;
}

int32 UCapabilitySystem::CountAwake() const
{
	int32 Count = 0;
	for (const FCapabilityScheduleBlock& Block : Blocks)
	{
		for (const uint8 Mark : Block.Awake)
		{
			Count += Mark != 0 ? 1 : 0;
		}
	}
	return Count;
}

int32 UCapabilitySystem::CountDozing() const
{
	int32 Count = 0;
	for (const FCapabilityScheduleBlock& Block : Blocks)
	{
		for (const uint8 Mark : Block.Awake)
		{
			Count += Mark > 1 ? 1 : 0;
		}
	}
	return Count;
}

TArray<UBaseCapability*> UCapabilitySystem::GetScheduledCapabilities() const
{
	TArray<UBaseCapability*> Out;
	Out.Reserve(NumScheduled);
	for (const int32 BlockIndex : BlockOrder)
	{
		for (UBaseCapability* Capability : Blocks[BlockIndex].Slots)
		{
			if (Capability)
			{
				Out.Add(Capability);
			}
		}
	}
	return Out;
}

void UCapabilitySystem::TickCapabilities(float DeltaTime)
{
	TickPhase(ECapabilityPhase::PrePhysics, DeltaTime);
	TickPhase(ECapabilityPhase::PostPhysics, DeltaTime);
	TickPhase(ECapabilityPhase::LateUpdate, DeltaTime);
}

void UCapabilitySystem::TickPhase(ECapabilityPhase Phase, float DeltaTime)
{
	check(IsInGameThread());
	// The whole phase, not only the slot loop: claim pruning and the net callbacks run listeners too, and one that ticks
	// the system from there would run the frame twice.
	if (!ensureMsgf(!bTickingCapabilities && !bInTickPhase, TEXT("Capability system cannot tick reentrantly.")))
	{
		return;
	}
	TGuardValue<bool> PhaseGuard(bInTickPhase, true);
	const uint64 PhaseStart = FPlatformTime::Cycles64();
	SectionMark = PhaseStart;
	const int32 PhaseIndex = static_cast<int32>(Phase);

	if (Phase == ECapabilityPhase::PrePhysics)
	{
		bFrameOpen = true;
		FrameAccumMs = 0.0;
		FMemory::Memzero(SectionCycles);
		FlushPendingMutations();
		MarkSection(ECapabilityScheduleSection::Mutations);
		++FrameSerial;
		CursorBlock = -1; // the frame is open and no slot has run: every scheduled capability is still ahead
		CursorSlot = MAX_int32;
		ScheduleTime += DeltaTime;
		NetPreFrame();
		MarkSection(ECapabilityScheduleSection::NetPre);
		FComponentIterationScope Scope(*this);
		for (UCapabilityComponent* Component : RegisteredComponents)
		{
			if (IsLive(Component) && Component->HasAnyClaims() && !Component->IsEndingPlay())
			{
				Component->PruneStaleClaims();
			}
		}
		MarkSection(ECapabilityScheduleSection::ClaimPrune);
	}
	else if (bRangesDirty)
	{
		ComputePhaseRanges();
	}

	bTickingCapabilities = true;
	// No block array is resized while the phase runs (adds wait in PendingAdds, removals leave holes).
	const int32 BlockEnd = FMath::Min(PhaseBegin[PhaseIndex + 1], BlockOrder.Num());
	for (int32 OrderIndex = PhaseBegin[PhaseIndex]; OrderIndex < BlockEnd; ++OrderIndex)
	{
		const FCapabilityScheduleBlock& Block = Blocks[BlockOrder[OrderIndex]];
		const int32 End = Block.Slots.Num();
		// Read live: a wake earlier in this pass flips a later slot, which then runs in this frame.
		const uint8* AwakeSlots = Block.Awake.GetData();
		const TObjectPtr<UBaseCapability>* Slots = Block.Slots.GetData();
		CursorBlock = OrderIndex;
		CursorSlot = -1;
		for (int32 Index = 0; Index < End; ++Index)
		{
			const uint8 Mark = AwakeSlots[Index];
			if (!Mark)
			{
				continue; // sleeping or removed: not even the capability object is touched
			}
			if (Mark != 1 && !IsDozePollFrame(Block, Index, Mark, FrameSerial))
			{
				continue; // dozing (InactivePollInterval): only its poll frames run it, untouched in between
			}
			UBaseCapability* Capability = Slots[Index];
			if (IsLive(Capability) && !Capability->bPendingRemoval)
			{
				CursorSlot = Index;
				if (Mark != 1)
				{
					// A dozing capability's poll frame: awake for this slot (the dozed time, this frame's included, is
					// folded in); it dozes again at the end of its slot if it stays idle.
					Capability->WakeSlot();
				}
#if CPUPROFILERTRACE_ENABLED
				if (CapabilitySystemCVars::bProfileScopes)
				{
					TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*Capability->GetClass()->GetName());
					Capability->UpdateCapability(DeltaTime, FrameSerial);
					continue;
				}
#endif
				Capability->UpdateCapability(DeltaTime, FrameSerial);
			}
		}
	}
	bTickingCapabilities = false;
	// The whole phase has run: a request from between the phases reaches only the later phases' slots this frame.
	CursorBlock = BlockEnd - 1;
	CursorSlot = MAX_int32;
	MarkSection(static_cast<ECapabilityScheduleSection>(static_cast<int32>(ECapabilityScheduleSection::SlotsPrePhysics) + PhaseIndex));

	if (Phase == ECapabilityPhase::LateUpdate)
	{
		NetPostFrame();
		MarkSection(ECapabilityScheduleSection::NetPost);
		if (bPhaseTicksRegistered)
		{
			RefreshPrerequisites();
		}
		MarkSection(ECapabilityScheduleSection::Prerequisites);
		CursorBlock = MAX_int32; // the frame is over: everything targets the next one
	}

	FrameAccumMs += FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - PhaseStart);
	if (Phase == ECapabilityPhase::LateUpdate && bFrameOpen)
	{
		EndFrameStats();
	}
}

void UCapabilitySystem::NetPreFrame()
{
	if (NetComponents.IsEmpty())
	{
		return;
	}
	FComponentIterationScope Scope(*this);
	for (UCapabilityComponent* Component : NetComponents)
	{
		if (!IsValid(Component) || Component->IsEndingPlay())
		{
			continue;
		}
		Component->CheckTearOff();
		if (!Component->IsNetworked())
		{
			DeferredComponentOps.Emplace(Component, EComponentOp::Unregister); // torn off: decides locally from now on
			DeferredComponentOps.Emplace(Component, EComponentOp::Register);
			continue;
		}
		Component->RefreshControl();
		if (Component->GetControlPlayer() && Component->GetOwner() && Component->GetOwner()->HasAuthority())
		{
			Component->KeepAwakeForClientControl();
		}
		Component->ApplyDueCrumbs();
		Component->WakeIfControlFlipped();
	}
}

void UCapabilitySystem::NetPostFrame()
{
	if (NetComponents.IsEmpty())
	{
		return;
	}
	FComponentIterationScope Scope(*this);
	const bool bDumpState = !bStateDumped && CapabilityTestHooks::IsStateDumpDue();
	for (UCapabilityComponent* Component : NetComponents)
	{
		if (IsValid(Component) && !Component->IsEndingPlay() && Component->IsNetworked())
		{
			// Possession or SetControlPlayer later in the frame (timers run after PostPhysics) still gets its epoch
			// before the frame's crumbs and properties go out.
			Component->RefreshControl();
			Component->FlushOutgoing();
			if (Component->GetOwner() && Component->GetOwner()->HasAuthority())
			{
				Component->RebuildServerSnapshot();
				Component->RunDeferredOwnerActions();
			}
			if (bDumpState)
			{
				Component->LogState();
			}
		}
	}
	if (bDumpState)
	{
		bStateDumped = true;
		CapabilityNetLog::Flush();
	}
}

void UCapabilitySystem::RefreshPrerequisites()
{
	FComponentIterationScope Scope(*this);
	for (UCapabilityComponent* Component : RegisteredComponents)
	{
		if (IsLive(Component) && !Component->IsEndingPlay())
		{
			RefreshPrerequisitesOf(*Component);
		}
	}
}

void UCapabilitySystem::RefreshPrerequisitesOf(UCapabilityComponent& Component)
{
	FCapabilityPhaseTickFunction& PrePhysics = PhaseTicks[0];
	AActor* Owner = Component.GetOwner();
	if (!Owner)
	{
		return;
	}
	{
		// A miss is searched again whenever the owner's component count changes (a movement component added later).
		const int32 NumOwnerComponents = Owner->GetComponents().Num();
		// The count first: the weak pointer's check costs an object-array lookup.
		if (Component.PrereqSearchedComponents != NumOwnerComponents && !Component.PrereqMovement.IsValid())
		{
			Component.PrereqSearchedComponents = NumOwnerComponents;
			if (UMovementComponent* Movement = Owner->FindComponentByClass<UMovementComponent>())
			{
				// Movement-phase capabilities write velocity/input before the movement component simulates.
				Movement->PrimaryComponentTick.AddPrerequisite(this, PrePhysics);
				Component.PrereqMovement = Movement;
			}
		}
		if (const APawn* Pawn = Cast<APawn>(Owner))
		{
			AController* Controller = Pawn->GetController();
			if (Controller != Component.PrereqController.Get())
			{
				// A controller that left this pawn stops gating the whole schedule once no other pawn needs it.
				if (Component.PrereqControllerHeld != FObjectKey())
				{
					ReleaseControllerPrereq(Component.PrereqControllerHeld);
					Component.PrereqControllerHeld = FObjectKey();
				}
				Component.PrereqController = Controller;
				const APlayerController* PlayerController = Cast<APlayerController>(Controller);
				if (PlayerController && PlayerController->IsLocalController())
				{
					// Input recorded by Enhanced Input in the controller tick is visible in the same frame.
					RetainControllerPrereq(Controller);
					Component.PrereqControllerHeld = FObjectKey(Controller);
				}
			}
		}
	}
}

void UCapabilitySystem::RetainControllerPrereq(AController* Controller)
{
	if (ControllerPrereqRefs.FindOrAdd(FObjectKey(Controller))++ == 0)
	{
		PhaseTicks[0].AddPrerequisite(Controller, Controller->PrimaryActorTick);
	}
}

void UCapabilitySystem::ReleaseControllerPrereq(const FObjectKey& Key)
{
	int32* Count = ControllerPrereqRefs.Find(Key);
	if (!Count || --*Count > 0)
	{
		return;
	}
	ControllerPrereqRefs.Remove(Key);
	if (AController* Controller = Cast<AController>(Key.ResolveObjectPtr()))
	{
		PhaseTicks[0].RemovePrerequisite(Controller, Controller->PrimaryActorTick);
	}
}

void UCapabilitySystem::MarkSection(ECapabilityScheduleSection Section)
{
	const uint64 Now = FPlatformTime::Cycles64();
	SectionCycles[static_cast<int32>(Section)] += Now - SectionMark;
	SectionMark = Now;
}

void UCapabilitySystem::EndFrameStats()
{
	bFrameOpen = false;
	++Stats.Frames;
	Stats.LastFrameMs = FrameAccumMs;
	Stats.AvgFrameMs = Stats.Frames == 1 ? FrameAccumMs : Stats.AvgFrameMs + (FrameAccumMs - Stats.AvgFrameMs) * 0.01;
	for (int32 Section = 0; Section < FCapabilityScheduleStats::NumSections; ++Section)
	{
		const double Ms = FPlatformTime::ToMilliseconds64(SectionCycles[Section]);
		Stats.LastSectionMs[Section] = Ms;
		Stats.AvgSectionMs[Section] = Stats.Frames == 1 ? Ms : Stats.AvgSectionMs[Section] + (Ms - Stats.AvgSectionMs[Section]) * 0.01;
	}
	Stats.MaxFrameMs = FMath::Max(Stats.MaxFrameMs, FrameAccumMs);
	StatsWindowMax = FMath::Max(StatsWindowMax, FrameAccumMs);

	// Test hook for unattended multi-process runs: -CapQuitAfter=<world seconds> exits cleanly (logs flushed).
	const double QuitAfter = CapabilityTestHooks::GetQuitAfter();
	if (((QuitAfter > 0.0 && GetWorld() && GetWorld()->GetTimeSeconds() > QuitAfter) || CapabilityTestHooks::IsQuitUtcDue()) && !IsEngineExitRequested())
	{
		CapabilityNetLog::LogWorldLine(GetWorld(), FString::Printf(TEXT("ev=final frames=%llu avg_ms=%.4f max_ms=%.4f scheduled=%d"),
			Stats.Frames, Stats.AvgFrameMs, Stats.MaxFrameMs, NumScheduled));
		CapabilityNetLog::Flush();
		RequestEngineExit(TEXT("CapQuitAfter"));
	}

	if (!CapabilityNetLog::IsEnabled())
	{
		return;
	}
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	if (Now - StatsWindowStart < CapabilitySystemCVars::StatsInterval)
	{
		return;
	}
	StatsWindowStart = Now;
	// Counters of components destroyed so far are kept, so the totals cover the whole run.
	FCapabilityNetStats Sum = RetiredNetStats;
	for (const UCapabilityComponent* Component : NetComponents)
	{
		if (IsValid(Component))
		{
			AccumulateNetStats(Sum, Component->GetNetStats());
		}
	}
	int32 InBps = 0, OutBps = 0, Connections = 0;
	int64 InTotal = 0, OutTotal = 0;
	if (const UNetDriver* Driver = World ? World->GetNetDriver() : nullptr)
	{
		auto AddConnection = [&](const UNetConnection* Connection) {
			InBps += Connection->InBytesPerSecond;
			OutBps += Connection->OutBytesPerSecond;
			InTotal += Connection->InTotalBytes;
			OutTotal += Connection->OutTotalBytes;
			++Connections;
		};
		if (Driver->ServerConnection)
		{
			AddConnection(Driver->ServerConnection);
		}
		for (const UNetConnection* Connection : Driver->ClientConnections)
		{
			if (Connection)
			{
				AddConnection(Connection);
			}
		}
	}
	CapabilityNetLog::LogWorldLine(World, FString::Printf(
		TEXT("ev=stats frames=%llu avg_ms=%.4f win_max_ms=%.4f scheduled=%d awake=%d netcomps=%d sent=%u recv=%u applied=%u rejected=%u stale=%u maxq=%u reconciled=%u resyncs=%u conns=%d in_Bps=%d out_Bps=%d in_total=%lld out_total=%lld batches=%u wire_bits=%llu relay_fan_bits=%llu snap_upd=%u relayed=%u ignored=%u undo=%u comp_mismatch=%u"),
		Stats.Frames, Stats.AvgFrameMs, StatsWindowMax, NumScheduled, CountAwake(), NetComponents.Num(), Sum.Sent, Sum.Received, Sum.Applied, Sum.Rejected,
		Sum.DroppedStale, Sum.MaxQueue, Sum.Reconciled, Sum.Resyncs, Connections, InBps, OutBps, InTotal, OutTotal, Sum.SentBatches, Sum.SentBits,
		Sum.RelayFanoutBits, Sum.SnapshotUpdates, Sum.Relayed, Sum.Ignored, Sum.RejectNotices, Sum.CompositionMismatches));
	StatsWindowMax = 0.0;
}

void UCapabilitySystem::AccumulateNetStats(FCapabilityNetStats& Into, const FCapabilityNetStats& From)
{
	Into.Sent += From.Sent;
	Into.Received += From.Received;
	Into.Applied += From.Applied;
	Into.Rejected += From.Rejected;
	Into.DroppedStale += From.DroppedStale;
	Into.MaxQueue = FMath::Max(Into.MaxQueue, From.MaxQueue);
	Into.Reconciled += From.Reconciled;
	Into.Resyncs += From.Resyncs;
	Into.SentBatches += From.SentBatches;
	Into.SentBits += From.SentBits;
	Into.RelayFanoutBits += From.RelayFanoutBits;
	Into.SnapshotUpdates += From.SnapshotUpdates;
	Into.Relayed += From.Relayed;
	Into.Ignored += From.Ignored;
	Into.RejectNotices += From.RejectNotices;
	Into.CompositionMismatches += From.CompositionMismatches;
}
