// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"

/** `showdebug capabilities` exists outside Shipping only; there the module registers nothing. */
#define CAPABILITIES_WITH_SHOWDEBUG (!UE_BUILD_SHIPPING)

#if CAPABILITIES_WITH_SHOWDEBUG

/**
 * `showdebug capabilities`: AHUD::OnShowDebugInfo draws CapabilityDebug::MakeTextLines for the HUD's debug target (the
 * view target, or the actor picked with PageUp/PageDown or the reticle). The HUD broadcasts only while a `showdebug`
 * category is on, and the handler returns at once unless it is this one.
 */
namespace CapabilityShowDebug
{
	/** The `showdebug` name (FName, compared without case). */
	extern const FName DisplayName;

	void Register();
	void Unregister();
}

#endif
