// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "GameplayDebuggerCategory_Capabilities.h"
#include "Modules/ModuleManager.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU
#include "GameplayDebugger.h"
#endif

/** Registers the `Capabilities` Gameplay Debugger category where the target uses the debugger; otherwise does nothing. */
class FCapabilitiesDebuggerModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if WITH_GAMEPLAY_DEBUGGER_MENU
		IGameplayDebugger& Debugger = IGameplayDebugger::Get();
		Debugger.RegisterCategory(FGameplayDebuggerCategory_Capabilities::CategoryName,
			IGameplayDebugger::FOnGetCategory::CreateStatic(&FGameplayDebuggerCategory_Capabilities::MakeInstance),
			EGameplayDebuggerCategoryState::Disabled);
		Debugger.NotifyCategoriesChanged();
#endif
	}

	virtual void ShutdownModule() override
	{
#if WITH_GAMEPLAY_DEBUGGER_MENU
		if (IGameplayDebugger::IsAvailable())
		{
			IGameplayDebugger::Get().UnregisterCategory(FGameplayDebuggerCategory_Capabilities::CategoryName);
			IGameplayDebugger::Get().NotifyCategoriesChanged();
		}
#endif
	}
};

IMPLEMENT_MODULE(FCapabilitiesDebuggerModule, CapabilitiesDebugger)
