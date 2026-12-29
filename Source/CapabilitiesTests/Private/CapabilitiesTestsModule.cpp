// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Modules/ModuleManager.h"

/**
 * The specs register their tags themselves (CapTests::EnsureTestTags, from Source/CapabilitiesTests/Tags) the first time
 * one runs: loading this module in an editor does not add test tags to the host's tag table or pickers.
 */
class FCapabilitiesTestsModule : public IModuleInterface
{
};

IMPLEMENT_MODULE(FCapabilitiesTestsModule, CapabilitiesTests)
