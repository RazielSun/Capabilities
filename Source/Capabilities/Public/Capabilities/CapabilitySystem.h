// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Capabilities/CapabilityTypes.h"
#include "Engine/EngineBaseTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"

#include "CapabilitySystem.generated.h"

class AController;
class UBaseCapability;
class UCapabilityComponent;
class UCapabilitySystem;

/** One engine tick function per frame phase; see ECapabilityPhase. */
struct FCapabilityPhaseTickFunction : public FTickFunction
{
	UCapabilitySystem* System = nullptr;
	ECapabilityPhase Phase = ECapabilityPhase::PrePhysics;

	virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread,
		const FGraphEventRef& MyCompletionGraphEvent) override;
	virtual FString DiagnosticMessage() override;
	virtual FName DiagnosticContext(bool bDetailed) override;
};

template <>
struct TStructOpsTypeTraits<FCapabilityPhaseTickFunction> : public TStructOpsTypeTraitsBase2<FCapabilityPhaseTickFunction>
{
	enum { WithCopy = false };
};

/**
 * One run of the schedule: the capabilities of one (tick group, group order), in registration order. Adds append, a
 * removal leaves a hole (skipped like a sleeper) and the block compacts itself once a quarter of it is holes, so a
 * composition change costs the blocks it touches, not the whole schedule.
 */
USTRUCT()
struct FCapabilityScheduleBlock
{
	GENERATED_BODY()

	uint8 Group = 0;
	int32 Order = 0;
	/** Null = hole (a removed capability). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UBaseCapability>> Slots;
	/**
	 * Parallel to Slots: 0 = sleeping or hole (skipped without touching the capability object), 1 = runs every frame,
	 * N > 1 = dozing (InactivePollInterval, 0.6.7): runs only in frames where (frame serial + Phase) % N == 0.
	 */
	TArray<uint8> Awake;
	/** Parallel to Slots: the owning component's schedule phase (staggers dozing capabilities across actors). */
	TArray<uint8> Phase;
	int32 Holes = 0;
	/** Index of this block in the system's BlockOrder (the schedule position used by same-frame requests). */
	int32 OrderPosition = 0;
};

/** The parts of one schedule frame, in the order they run (FCapabilityScheduleStats::LastSectionMs). */
enum class ECapabilityScheduleSection : uint8
{
	/** PrePhysics start: removals compacted, adds merged into their blocks. */
	Mutations,
	/** PrePhysics: stale claims pruned on every component that holds claims. */
	ClaimPrune,
	/** PrePhysics: incoming crumbs applied, control refreshed (networked components only). */
	NetPre,
	/** The capability slots of each phase (UpdateCapability: decisions and ticks). */
	SlotsPrePhysics,
	SlotsPostPhysics,
	SlotsLateUpdate,
	/** LateUpdate: crumbs flushed, server snapshots rebuilt (networked components only). */
	NetPost,
	/** LateUpdate end: movement and controller tick prerequisites refreshed. */
	Prerequisites,
	Num
};

CAPABILITIES_API const TCHAR* GetScheduleSectionName(ECapabilityScheduleSection Section);

/** Rolling cost of the capability schedule on this machine. */
struct FCapabilityScheduleStats
{
	static constexpr int32 NumSections = static_cast<int32>(ECapabilityScheduleSection::Num);

	double LastFrameMs = 0.0;
	double AvgFrameMs = 0.0;
	double MaxFrameMs = 0.0;
	uint64 Frames = 0;
	/** The last frame split by section (ECapabilityScheduleSection); the sections add up to LastFrameMs. */
	double LastSectionMs[NumSections] = {};
	/** Rolling average per section, weighted like AvgFrameMs. */
	double AvgSectionMs[NumSections] = {};
};

UCLASS()
class CAPABILITIES_API UCapabilitySystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	/** Fallback driver: only used when the phase tick functions are not registered or the legacy cvar is set. */
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	void RegisterComponent(UCapabilityComponent* Component);
	void UnregisterComponent(UCapabilityComponent* Component);
	void RegisterNetComponent(UCapabilityComponent* Component);
	void RegisterCapability(UBaseCapability* Capability);
	void UnregisterCapability(UBaseCapability* Capability);

	/** Runs every phase back to back (tests, legacy tickable mode). */
	void TickCapabilities(float DeltaTime);
	void TickPhase(ECapabilityPhase Phase, float DeltaTime);

	/** The schedule in order (a copy; capabilities removed this frame are no longer in it). */
	TArray<UBaseCapability*> GetScheduledCapabilities() const;
	int32 GetNumScheduled() const { return NumScheduled; }
	int32 GetNumPendingAdds() const { return PendingAdds.Num(); }
	uint64 GetFrameSerial() const { return FrameSerial; }
	/** The next capability frame: what an input edge recorded now is stamped with (UCapabilityInputComponent). */
	uint64 GetRequestTargetSerial() const { return FrameSerial + 1; }
	/**
	 * The soonest capability frame in which this capability's slot runs: this frame while the frame is open and its slot
	 * comes later in the schedule (a request or wake from a capability earlier in the schedule, or from anything that runs
	 * between the phases), otherwise the next one (its slot ran or is running, the frame is over, or it is not scheduled
	 * yet). RequestActivation and Wake target it (0.6.6).
	 */
	uint64 GetSoonestSerialFor(const UBaseCapability* Capability) const;
	bool UsesPhaseTicks() const;
	const FCapabilityScheduleStats& GetStats() const { return Stats; }
	const TSet<TObjectPtr<UCapabilityComponent>>& GetNetComponents() const { return NetComponents; }
	/** Sum of the schedule's frame deltas (sleeping capabilities measure their idle time with it). */
	double GetScheduleTime() const { return ScheduleTime; }
	/** Scheduled capabilities that are not sleeping, dozing ones included (O(n), for stats and tests). */
	int32 CountAwake() const;
	/** Scheduled capabilities dozing between InactivePollInterval poll frames (O(n), for stats and tests; 0.6.7). */
	int32 CountDozing() const;
	/** UBaseCapability::Sleep/Wake: flips the capability's slot in the awake mask. */
	void SetScheduleSlotAwake(UBaseCapability* Capability, bool bAwake) { SetScheduleSlotMark(Capability, bAwake ? 1 : 0); }
	/** The slot's mark in the awake mask: 0 asleep, 1 every frame, N > 1 dozing (see FCapabilityScheduleBlock::Awake). */
	void SetScheduleSlotMark(UBaseCapability* Capability, uint8 Mark);

private:
	void EnsurePhaseTicks();
	void FlushPendingMutations();
	void MergePendingAdds();
	void ComputePhaseRanges();
	/** Block of a (group, order), created (and placed in the order) on first use. */
	int32 FindOrAddBlock(uint8 Group, int32 Order);
	void CompactBlock(int32 BlockIndex);
	void RefreshPrerequisites();
	/** Movement and local-controller tick prerequisites of one component. */
	void RefreshPrerequisitesOf(UCapabilityComponent& Component);
	/** PrePhysics waits for a local controller while any component's pawn is possessed by it (counted per controller). */
	void RetainControllerPrereq(AController* Controller);
	void ReleaseControllerPrereq(const FObjectKey& Key);
	void NetPreFrame();
	void NetPostFrame();
	/** Charges the time since the last mark to Section. */
	void MarkSection(ECapabilityScheduleSection Section);
	void EndFrameStats();
	static void AccumulateNetStats(FCapabilityNetStats& Into, const FCapabilityNetStats& From);

	/**
	 * Component sets are iterated while user code runs (OnActivated, OnCrumbEvent, OnActiveTagChanged), which may
	 * spawn or destroy actors with capability components: registrations made meanwhile are applied after the loop.
	 */
	struct FComponentIterationScope
	{
		explicit FComponentIterationScope(UCapabilitySystem& InSystem) : System(InSystem) { ++System.ComponentIterationDepth; }
		~FComponentIterationScope();
		UCapabilitySystem& System;
	};
	enum class EComponentOp : uint8 { Register, Unregister, RegisterNet };
	void ApplyComponentOp(UCapabilityComponent* Component, EComponentOp Op);
	void FlushDeferredComponentOps();

	/** Blocks never move (a capability keeps its block index); BlockOrder lists them in schedule order. */
	UPROPERTY(Transient)
	TArray<FCapabilityScheduleBlock> Blocks;
	TArray<int32> BlockOrder;
	TMap<uint64, int32> BlockByKey;
	/** Blocks with holes, compacted at the next frame start when worth it. */
	TArray<int32> HoledBlocks;
	int32 NumScheduled = 0;
	double ScheduleTime = 0.0;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UBaseCapability>> PendingAdds;
	UPROPERTY(Transient)
	TSet<TObjectPtr<UCapabilityComponent>> RegisteredComponents;
	UPROPERTY(Transient)
	TSet<TObjectPtr<UCapabilityComponent>> NetComponents;

	/** Not a UPROPERTY: only filled and drained within one iteration scope (no GC can run in between). */
	TArray<TPair<TObjectPtr<UCapabilityComponent>, EComponentOp>> DeferredComponentOps;
	int32 ComponentIterationDepth = 0;
	bool bStateDumped = false;

	FCapabilityPhaseTickFunction PhaseTicks[static_cast<int32>(ECapabilityPhase::Num)];
	/** Ranges of BlockOrder per phase. */
	int32 PhaseBegin[static_cast<int32>(ECapabilityPhase::Num) + 1] = {};

	uint64 FrameSerial = 0;
	uint64 NextRegisterOrder = 0;
	/** The next component's schedule phase (wraps at 256): consecutive components doze on consecutive frames. */
	uint32 NextComponentPhase = 0;
	/**
	 * Where this frame's slot loop is: the BlockOrder position of the block running or last run and the slot index in it
	 * (-1 before its first slot, MAX_int32 once it is done). MAX_int32 / MAX_int32 between frames. GetSoonestSerialFor.
	 */
	int32 CursorBlock = MAX_int32;
	int32 CursorSlot = MAX_int32;
	bool bTickingCapabilities = false;
	/** Set for a whole TickPhase (pruning, slots, net callbacks): the re-entry guard. */
	bool bInTickPhase = false;
	bool bRangesDirty = true;
	bool bPhaseTicksRegistered = false;
	bool bFrameOpen = false;

	double FrameAccumMs = 0.0;
	/** This frame's cycles per section and the end of the last measured section (one clock read per section). */
	uint64 SectionCycles[FCapabilityScheduleStats::NumSections] = {};
	uint64 SectionMark = 0;
	double StatsWindowStart = 0.0;
	double StatsWindowMax = 0.0;
	FCapabilityScheduleStats Stats;
	/** Net counters of components already unregistered (destroyed projectiles, travelled pawns). */
	FCapabilityNetStats RetiredNetStats;
	/** Local controllers PrePhysics depends on, with the number of components that need each (L4: released on unpossess). */
	TMap<FObjectKey, int32> ControllerPrereqRefs;
};
