// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

using UnrealBuildTool;

public class Capabilities : ModuleRules
{
	public Capabilities(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Public headers carry FGameplayTag, FInputActionValue and ETriggerEvent.
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "GameplayTags", "EnhancedInput" });

		// The movement trail suppresses ReplicatedMovement through the property-condition manager.
		PrivateDependencyModuleNames.AddRange(new string[] { "NetCore" });
	}
}
