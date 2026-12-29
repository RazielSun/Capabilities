// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

using UnrealBuildTool;

public class CapabilitiesDebugger : ModuleRules
{
	public CapabilitiesDebugger(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Capabilities" });

		// The engine's pattern for an optional Gameplay Debugger category: depends on GameplayDebugger and defines
		// WITH_GAMEPLAY_DEBUGGER_MENU=1 only where the target uses the debugger (bUseGameplayDebugger, by default not in
		// Shipping or Test); elsewhere the module compiles to nothing.
		SetupGameplayDebuggerSupport(Target);
	}
}
