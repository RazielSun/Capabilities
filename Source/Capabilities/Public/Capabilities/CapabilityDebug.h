// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

class AActor;
class UWorld;

/**
 * One capability as the debug surface sees it. Plain data on purpose: the snapshot has no
 * reflected consumer, and both the log dump and the debug window tab read the same rows.
 */
struct FCapabilityDebugRow
{
	FString OwnerName;
	FString ComponentName;
	FString DebugCategory;
	FString ClassName;
	FString TickGroupName;
	int32 TickGroupOrder = 0;
	uint64 RegisterOrder = 0;
	bool bActive = false;
	bool bSleeping = false;
	/** Between InactivePollInterval poll frames (0.6.7); shown as idle, with "(dozing)" in the dump. */
	bool bDozing = false;
	/** Active duration while active, deactive duration otherwise. */
	float Duration = 0.0f;
	/** Inactive rows: no blocker vetoes an activation (the debug view never calls ShouldActivate, which is game code). */
	bool bCouldActivate = false;
	/** False for active rows, where `CouldActivate()` has no meaning and must not read as a failure. */
	bool bCouldActivateApplicable = false;
	FString CapabilityTags;
	FString Blockers;
	/**
	 * The requirements layer: "-" without requirements, "met", or what fails: "missing:<required tags not published>",
	 * "present:<excluded tags published>", "query:fails". Shown for active rows too (bDeactivateWhenRequirementsLost).
	 */
	FString Requirements;
	/** MeetsActivationRequirements(), the verdict Requirements explains (true without requirements). */
	bool bRequirementsMet = true;
	FString ActivePublications;
	FString NetMode;
	/** "ctl" on the deciding machine, "rem" on replaying ones, "-" offline. */
	FString NetSide;
	uint32 LastSeq = 0;
	int32 QueuedCrumbs = 0;
};

/** Rows in system schedule order, plus the frame and filter they were taken under. */
struct FCapabilityDebugSnapshot
{
	TArray<FCapabilityDebugRow> Rows;
	uint64 FrameSerial = 0;
	FString Filter;
};

/** What a text line shows; a renderer picks its colour from it (GetLineColorName). The text says the same in words. */
enum class ECapabilityDebugLineKind : uint8
{
	/** The summary, an owner, or a note (no rows, nothing passes the filter). */
	Header,
	Active,
	/** Inactive and awake: nothing vetoes it; whether it starts is up to its ShouldActivate. */
	Idle,
	/** Inactive and sleeping (request-only or between polls); nothing vetoes it. */
	Sleeping,
	/** Inactive, and a blocker of someone else vetoes it. */
	Blocked,
	/** Inactive, not blocked, and its requirements fail. */
	Unmet,
};

/** One line of the on-screen views (`showdebug capabilities`, the Gameplay Debugger category). */
struct FCapabilityDebugTextLine
{
	FString Text;
	ECapabilityDebugLineKind Kind = ECapabilityDebugLineKind::Header;
};

namespace CapabilityDebug
{
	/** True while `capabilities.Debug` is set. */
	CAPABILITIES_API bool IsEnabled();

	/** Builds one snapshot of the world's capability schedule. Allocates only when called. */
	CAPABILITIES_API FCapabilityDebugSnapshot Collect(const UWorld* World);

	/** Logs one `Capabilities dump:` header plus one line per filtered row to LogCapabilities. */
	CAPABILITIES_API void Dump(const UWorld* World);

	/** Case-insensitive match of the current filter against owner, category, or class. */
	CAPABILITIES_API bool PassesFilter(const FCapabilityDebugRow& Row);

	/** The same match against a given filter (an empty one passes every row). */
	CAPABILITIES_API bool PassesFilter(const FCapabilityDebugRow& Row, const FString& Filter);

	/** Filter storage lives in CapabilityDebug.cpp. */
	CAPABILITIES_API FString GetFilter();
	CAPABILITIES_API void SetFilter(const FString& InFilter);

	/**
	 * The actor whose capabilities a view of `Actor` shows: the actor itself when it has a capability component, else
	 * its controller (for a pawn) or its pawn (for a controller) when that one has. Null when none has.
	 */
	CAPABILITIES_API const AActor* FindDebugTarget(const AActor* Actor);

	/** One snapshot of a single actor's capabilities, in schedule order; no rows without a capability component. */
	CAPABILITIES_API FCapabilityDebugSnapshot CollectActor(const AActor* Actor);

	/**
	 * Pure: the text lines the on-screen views draw for a snapshot. A summary line, then per owner one line with its
	 * published tags and one line per row that passes Snapshot.Filter:
	 * `<state> <class> <group>/<order> <duration>s [category] tags=... blockers=... requirements=...` (and `net=...` for a
	 * networked row), state being active, idle, sleeping, blocked or unmet (ECapabilityDebugLineKind).
	 */
	CAPABILITIES_API TArray<FCapabilityDebugTextLine> MakeTextLines(const FCapabilityDebugSnapshot& Snapshot);

	/**
	 * True while `showdebug capabilities` is hooked into AHUD::OnShowDebugInfo: from module startup outside Shipping,
	 * except on a dedicated server. The HUD calls it only while a `showdebug` category is shown.
	 */
	CAPABILITIES_API bool IsShowDebugRegistered();

	/** A colour name of the engine's colour list (FColorList) for a line kind: green, white, grey, red, orange, yellow. */
	CAPABILITIES_API const TCHAR* GetLineColorName(ECapabilityDebugLineKind Kind);
}
