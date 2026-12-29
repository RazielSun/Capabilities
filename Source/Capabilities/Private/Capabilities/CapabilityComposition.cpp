// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityComposition.h"

#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityTypes.h"
#include "GameFramework/Actor.h"

namespace CapabilityCompositionPrivate
{
	bool Composes(const UCapabilityComponent& Component, const UClass* Class)
	{
		return Component.DefaultCapabilities.Contains(Class) || Component.OmittedNativeCapabilities.Contains(Class)
			|| Component.InstancedCapabilities.ContainsByPredicate(
				[Class](const UBaseCapability* Capability) { return Capability && Capability->GetClass() == Class; });
	}

	/** The native class's component of the same name, or null when the actor is native or the parent has none. */
	const UCapabilityComponent* FindNativeTemplate(const UCapabilityComponent& Component)
	{
		const AActor* Owner = Component.GetOwner();
		const UClass* Native = Owner ? Owner->GetClass() : nullptr;
		while (Native && Native->HasAnyClassFlags(CLASS_CompiledFromBlueprint))
		{
			Native = Native->GetSuperClass();
		}
		if (!Native || Native == Owner->GetClass())
		{
			return nullptr;
		}
		AActor* NativeDefaults = Native->GetDefaultObject<AActor>();
		return NativeDefaults ? Cast<UCapabilityComponent>(NativeDefaults->GetDefaultSubobjectByName(Component.GetFName())) : nullptr;
	}
}

TArray<UClass*> CapabilityComposition::FindDroppedNative(const UCapabilityComponent& Component)
{
	using namespace CapabilityCompositionPrivate;
	TArray<UClass*> Dropped;
	const UCapabilityComponent* Template = FindNativeTemplate(Component);
	if (!Template || Template == &Component)
	{
		return Dropped;
	}
	for (const UBaseCapability* Capability : Template->InstancedCapabilities)
	{
		if (Capability && !Composes(Component, Capability->GetClass()))
		{
			Dropped.AddUnique(Capability->GetClass());
		}
	}
	for (const TSubclassOf<UBaseCapability>& Class : Template->DefaultCapabilities)
	{
		if (Class && !Composes(Component, Class))
		{
			Dropped.AddUnique(Class);
		}
	}
	return Dropped;
}

TArray<UClass*> CapabilityComposition::FindDroppedNative(const AActor& Actor)
{
	TArray<UClass*> Dropped;
	TInlineComponentArray<UCapabilityComponent*> Components;
	Actor.GetComponents(Components);
	for (const UCapabilityComponent* Component : Components)
	{
		if (Component)
		{
			for (UClass* Class : FindDroppedNative(*Component))
			{
				Dropped.AddUnique(Class);
			}
		}
	}
	return Dropped;
}

void CapabilityComposition::WarnDroppedNative(const UCapabilityComponent& Component)
{
#if !UE_BUILD_SHIPPING
	for (const UClass* Class : FindDroppedNative(Component))
	{
		const AActor* Owner = Component.GetOwner();
		UE_LOG(LogCapabilities, Warning, TEXT("%s (%s) does not compose %s, which its native class does: the Blueprint's "
			"capability array was saved before it was added, so it never runs. Add it to the Blueprint's InstancedCapabilities, "
			"or list it in OmittedNativeCapabilities if it is left out on purpose."),
			*GetNameSafe(Owner), *GetNameSafe(Owner ? Owner->GetClass() : nullptr), *GetNameSafe(Class));
	}
#endif
}
