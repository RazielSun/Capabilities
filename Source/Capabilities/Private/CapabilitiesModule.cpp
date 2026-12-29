// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityNetLog.h"
#include "Capabilities/CapabilityShowDebug.h"
#include "Modules/ModuleManager.h"

class FCapabilitiesModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if CAPABILITIES_WITH_SHOWDEBUG
		CapabilityShowDebug::Register();
#endif
	}

	virtual void ShutdownModule() override
	{
#if CAPABILITIES_WITH_SHOWDEBUG
		CapabilityShowDebug::Unregister();
#endif
		CapabilityNetLog::Shutdown();
	}
};

IMPLEMENT_MODULE(FCapabilitiesModule, Capabilities)
