// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

using UnrealBuildTool;

public class CapabilitiesTests : ModuleRules
{
	public CapabilitiesTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "GameplayTags", "EnhancedInput", "Capabilities", "Projects" });
		// The Blueprint drift spec creates a Blueprint of a test actor (FKismetEditorUtilities).
		PrivateDependencyModuleNames.Add("UnrealEd");
		// The Gameplay Debugger category specs; WITH_GAMEPLAY_DEBUGGER_MENU guards them where the target has no debugger.
		PrivateDependencyModuleNames.Add("CapabilitiesDebugger");
		SetupGameplayDebuggerSupport(Target);
	}
}

