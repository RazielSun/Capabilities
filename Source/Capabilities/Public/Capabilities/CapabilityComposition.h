// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

class AActor;
class UCapabilityComponent;

/**
 * Blueprint drift. A Blueprint subclass saves its own copy of a capability component's InstancedCapabilities (the
 * instances are its own subobjects, so the array always differs from the parent's and is always serialized). A
 * capability the C++ parent composes after the Blueprint was last saved exists only in the parent: the Blueprint's
 * actors never run it, and nothing fails. These helpers compare an actor (or a Blueprint's default object) with its
 * nearest native class; UCapabilityComponent::BeginPlay warns about each such capability outside Shipping.
 */
namespace CapabilityComposition
{
	/**
	 * Capability classes the nearest native class composes in the same-named capability component (InstancedCapabilities
	 * and DefaultCapabilities) that this component lacks, without the ones listed in its OmittedNativeCapabilities.
	 * Empty for a component of a native actor, or one the native class does not create.
	 */
	CAPABILITIES_API TArray<UClass*> FindDroppedNative(const UCapabilityComponent& Component);

	/** The same for every capability component of the actor (a Blueprint's default object works too). */
	CAPABILITIES_API TArray<UClass*> FindDroppedNative(const AActor& Actor);

	/** Logs one warning per dropped capability of the component to LogCapabilities; nothing in Shipping. */
	CAPABILITIES_API void WarnDroppedNative(const UCapabilityComponent& Component);
}
