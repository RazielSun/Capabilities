// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

using UnrealBuildTool;

public class CapabilitiesDemo : ModuleRules
{
	public CapabilitiesDemo(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// Public headers carry capability, gameplay tag and character types.
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "GameplayTags", "Capabilities" });
		// Input actions and the mapping context are made in code (no assets), from Enhanced Input and the engine's keys.
		PrivateDependencyModuleNames.AddRange(new string[] { "EnhancedInput", "InputCore" });
	}
}
