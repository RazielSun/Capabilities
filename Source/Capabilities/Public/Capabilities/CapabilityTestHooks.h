// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

/**
 * Command-line hooks for unattended multi-process tests (Tools/net_win64.ps1). Compiled out of Shipping unless the
 * host target opts in with `ProjectDefinitions.Add("CAPABILITIES_TEST_HOOKS=1")` (a dedicated test target only:
 * `-CapNetLog=<path>` writes an arbitrary file and `-CapTravel=` bypasses Shipping's map-override ban).
 * Where compiled in, every hook also needs `-CapTestHooks` on the command line; without it they are all inert.
 */
#ifndef CAPABILITIES_TEST_HOOKS
#define CAPABILITIES_TEST_HOOKS (!UE_BUILD_SHIPPING)
#endif

namespace CapabilityTestHooks
{
	/** `-CapTestHooks` is on the command line of a build that compiles the hooks in. */
	CAPABILITIES_API bool AreEnabled();
	/** `-CapClockSkew=<seconds>`: added to this process's control clock (simulates machines with different uptimes). */
	CAPABILITIES_API double GetClockSkew();
	/**
	 * `-CapQuiesceUtc=<unix seconds>`: from that moment crumb capabilities stop deciding and network blocks stop
	 * changing, so every process converges; four seconds later each world logs its crumb state (`ev=state`) once.
	 */
	CAPABILITIES_API bool IsQuiescing();
	CAPABILITIES_API bool IsStateDumpDue();
	/** `-CapQuitAfter=<world seconds>`; 0 when unset. */
	CAPABILITIES_API double GetQuitAfter();
	/** `-CapQuitUtc=<unix seconds>`: quit at a wall time shared by every process of a run (clients before the server). */
	CAPABILITIES_API bool IsQuitUtcDue();
	/** `-CapTravel=<url>`; empty when unset. */
	CAPABILITIES_API const FString& GetTravelUrl();
}
