// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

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

	/** Filter storage lives in CapabilityDebug.cpp; any renderer (an ImGui tab, a HUD) lives in the host. */
	CAPABILITIES_API FString GetFilter();
	CAPABILITIES_API void SetFilter(const FString& InFilter);
}
