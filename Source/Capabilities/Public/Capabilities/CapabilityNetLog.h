// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

class AActor;
class UBaseCapability;
class UCapabilityComponent;
class UWorld;
struct FCapabilityCrumb;

/**
 * Line-based crumb trace written to a plain file (UE_LOG is compiled out of Shipping). Enabled by `-CapNetLog=<path>`
 * on the command line or the `capabilities.Net.LogFile` cvar; `-CapNetTag=<name>` labels the process. Compiled only
 * with CAPABILITIES_TEST_HOOKS (not in Shipping by default; see CapabilityTestHooks.h). Lines are `key=value` pairs; Tools/net_compare.py joins them across processes by
 * (actor net guid, epoch, seq) and uses `wall=` (FPlatformTime, shared by processes on one machine) for latency.
 */
namespace CapabilityNetLog
{
	CAPABILITIES_API bool IsEnabled();
	/** EpochOverride >= 0 logs that epoch instead of the component's current one (stale batches). */
	CAPABILITIES_API void LogCrumb(const UCapabilityComponent* Component, const TCHAR* Event, const FCapabilityCrumb& Crumb, const UBaseCapability* Capability, int32 EpochOverride = -1);
	CAPABILITIES_API void LogEpoch(const UCapabilityComponent* Component);
	CAPABILITIES_API void LogNote(const UCapabilityComponent* Component, const FString& Note);
	/** Movement trail pose: control side at send time, remote side at its playback time (same control timeline). */
	CAPABILITIES_API void LogPose(const UCapabilityComponent* Component, const TCHAR* Event, double ControlTime, const FVector& Location, int32 EpochOverride = -1);
	CAPABILITIES_API void LogWorldLine(const UWorld* World, const FString& Line);
	CAPABILITIES_API FString GetActorKey(const AActor* Actor);
	CAPABILITIES_API void Flush();
	/** Closes the file (module shutdown). */
	CAPABILITIES_API void Shutdown();
}
