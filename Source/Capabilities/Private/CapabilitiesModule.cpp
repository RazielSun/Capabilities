// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityNetLog.h"
#include "Modules/ModuleManager.h"

class FCapabilitiesModule : public IModuleInterface
{
public:
	virtual void ShutdownModule() override
	{
		CapabilityNetLog::Shutdown();
	}
};

IMPLEMENT_MODULE(FCapabilitiesModule, Capabilities)
