// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityDebug.h"

#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilitySystem.h"
#include "Capabilities/CapabilityTagClaims.h"
#include "Capabilities/CapabilityTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"

namespace FCapabilityDebug
{
	bool bCapabilityDebugEnabled = false;
	FString GCapabilityDebugFilter;

	/** Instigator names of a claim, without Ignore (a capability's own claim on a tag it also blocks for others). */
	FString JoinInstigators(const FCapabilityTagEntry& Entry, const UObject* Ignore = nullptr)
	{
		TArray<FString> Names;
		for (const FCapabilityInstigator& Instigator : Entry.Instigators)
		{
			if (!Ignore || Instigator.Instigator.Get() != Ignore)
			{
				Names.Add(Instigator.InstigatorName.ToString());
			}
		}
		return FString::Join(Names, TEXT("+"));
	}

	FString FormatTags(const FGameplayTagContainer& Tags)
	{
		TArray<FString> Names;
		for (const FGameplayTag& Tag : Tags)
		{
			Names.Add(Tag.ToString());
		}
		return Names.IsEmpty() ? TEXT("-") : FString::Join(Names, TEXT(","));
	}

	/** The blockers that veto the capability: the claims matcher's verdict, so the row and `could` never disagree. */
	FString FormatMatchingBlockers(const UCapabilityComponent& Component, const UBaseCapability& Capability)
	{
		TArray<FGameplayTag, TInlineAllocator<8>> Expanded;
		FCapabilityTagClaims::ExpandWithParents(Capability.GetCapabilityTags(), Expanded);
		TArray<FGameplayTag> Tags;
		if (!Component.GetClaims().FindMatchingBlocks(Expanded, &Capability, &Tags))
		{
			return TEXT("-");
		}
		TArray<FString> Matches;
		for (const FGameplayTag& Tag : Tags)
		{
			const FCapabilityTagEntry* Entry = Component.GetBlockedTagClaims().Find(Tag);
			Matches.Add(FString::Printf(TEXT("%s(%s)"), *Tag.ToString(), Entry ? *JoinInstigators(*Entry, &Capability) : TEXT("")));
		}
		return FString::Join(Matches, TEXT(","));
	}

	/** What the requirements verdict rests on, read from the same claims as MeetsActivationRequirements(). */
	FString FormatRequirements(const UCapabilityComponent* Component, const UBaseCapability& Capability)
	{
		if (!Capability.HasActivationRequirements())
		{
			return TEXT("-");
		}
		if (!Component)
		{
			return TEXT("no component");
		}
		const FCapabilityTagClaims& Claims = Component->GetClaims();
		TArray<FString> Missing;
		for (const FGameplayTag& Tag : Capability.GetActivationRequiredTags())
		{
			if (!Claims.HasActiveTag(Tag))
			{
				Missing.Add(Tag.ToString());
			}
		}
		TArray<FString> Present;
		for (const FGameplayTag& Tag : Capability.GetActivationBlockedTags())
		{
			if (Claims.HasActiveTag(Tag))
			{
				Present.Add(Tag.ToString());
			}
		}
		const FGameplayTagQuery& Query = Capability.GetActivationQuery();
		const bool bQueryFails = !Query.IsEmpty() && !Query.Matches(Claims.MakeActiveTagContainer());
		TArray<FString> Parts;
		if (!Missing.IsEmpty()) Parts.Add(TEXT("missing:") + FString::Join(Missing, TEXT(",")));
		if (!Present.IsEmpty()) Parts.Add(TEXT("present:") + FString::Join(Present, TEXT(",")));
		if (bQueryFails) Parts.Add(TEXT("query:fails"));
		return Parts.IsEmpty() ? TEXT("met") : FString::Join(Parts, TEXT(" "));
	}

	/** Publications are exact actor-scoped tags, listed with the capability that published them. */
	FString FormatActivePublications(const UCapabilityComponent& Component)
	{
		TArray<FString> Published;
		for (const TPair<FGameplayTag, FCapabilityTagEntry>& Pair : Component.GetActiveTagClaims())
		{
			if (!Pair.Value.Instigators.IsEmpty())
			{
				Published.Add(FString::Printf(TEXT("%s(%s)"), *Pair.Key.ToString(), *JoinInstigators(Pair.Value)));
			}
		}
		return Published.IsEmpty() ? TEXT("-") : FString::Join(Published, TEXT(","));
	}

	FString TickGroupName(ECapabilityTickGroup Group)
	{
		const UEnum* Enum = StaticEnum<ECapabilityTickGroup>();
		return Enum ? Enum->GetNameStringByValue(static_cast<int64>(Group)) : FString::FromInt(static_cast<int32>(Group));
	}

	FCapabilityDebugRow MakeRow(const UBaseCapability& Capability)
	{
		FCapabilityDebugRow Row;
		const UCapabilityComponent* Component = Capability.GetCapabilityComponent();
		Row.OwnerName = GetNameSafe(Capability.GetOwnerActor());
		Row.ComponentName = GetNameSafe(Component);
		Row.DebugCategory = Capability.GetDebugCategory().ToString();
		Row.ClassName = GetNameSafe(Capability.GetClass());
		Row.TickGroupName = TickGroupName(Capability.GetTickGroup());
		Row.TickGroupOrder = Capability.GetTickGroupOrder();
		Row.RegisterOrder = Capability.GetRegisterOrder();
		Row.bActive = Capability.IsActive();
		Row.bSleeping = Capability.IsSleeping();
		Row.Duration = Row.bActive ? Capability.GetActiveDuration() : Capability.GetDeactiveDuration();
		Row.bCouldActivateApplicable = !Row.bActive;
		// Blockers only: ShouldActivate is game code (it may consume input, count calls or expect a request this frame).
		Row.bCouldActivate = Row.bCouldActivateApplicable && Component && Component->CanActivate(&Capability);
		Row.CapabilityTags = FormatTags(Capability.GetCapabilityTags());
		Row.Blockers = Component ? FormatMatchingBlockers(*Component, Capability) : TEXT("-");
		Row.Requirements = FormatRequirements(Component, Capability);
		Row.bRequirementsMet = Capability.MeetsActivationRequirements();
		Row.ActivePublications = Component ? FormatActivePublications(*Component) : TEXT("-");
		if (const UEnum* NetEnum = StaticEnum<ECapabilityNetMode>())
		{
			Row.NetMode = NetEnum->GetNameStringByValue(static_cast<int64>(Capability.GetNetMode()));
		}
		const bool bNet = Component && Component->IsNetworked();
		Row.NetSide = !bNet ? TEXT("-") : (Component->HasControl() ? TEXT("ctl") : TEXT("rem"));
		Row.LastSeq = bNet ? (Component->HasControl() ? Component->GetNextSeq() - 1 : Component->GetLastAppliedSeq()) : 0;
		Row.QueuedCrumbs = bNet ? Component->GetIncomingQueueNum() : 0;
		return Row;
	}

	FString FormatRow(const FCapabilityDebugRow& Row)
	{
		const FString CouldActivate = Row.bCouldActivateApplicable ? (Row.bCouldActivate ? TEXT("yes") : TEXT("no")) : TEXT("n/a");
		return FString::Printf(
			TEXT("%s/%s [%s] %s group=%s order=%d reg=%llu active=%s%s duration=%.3f could=%s tags=%s blockers=%s requirements=%s published=%s net=%s/%s seq=%u queued=%d"),
			*Row.OwnerName, *Row.ComponentName, *Row.DebugCategory, *Row.ClassName, *Row.TickGroupName,
			Row.TickGroupOrder, Row.RegisterOrder, Row.bActive ? TEXT("yes") : TEXT("no"), Row.bSleeping ? TEXT(" (sleeping)") : TEXT(""), Row.Duration,
			*CouldActivate, *Row.CapabilityTags, *Row.Blockers, *Row.Requirements, *Row.ActivePublications, *Row.NetMode, *Row.NetSide, Row.LastSeq, Row.QueuedCrumbs);
	}

	void ExecuteFilterCommand(const TArray<FString>& Args, UWorld*)
	{
		CapabilityDebug::SetFilter(FString::Join(Args, TEXT(" ")).TrimStartAndEnd());
	}

	FAutoConsoleVariableRef CVarCapabilityDebug(
		TEXT("capabilities.Debug"),
		bCapabilityDebugEnabled,
		TEXT("Show the capability inspector (developer builds only)."));

	FAutoConsoleCommandWithWorld CCmdCapabilityDump(
		TEXT("capabilities.Dump"),
		TEXT("Log the current capability schedule to LogCapabilities."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World) { CapabilityDebug::Dump(World); }));

	FAutoConsoleCommandWithWorldAndArgs CCmdCapabilityFilter(
		TEXT("capabilities.Filter"),
		TEXT("Filter capability debug rows by owner, category, or class. No argument clears the filter."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&ExecuteFilterCommand));
}

using namespace FCapabilityDebug;

bool CapabilityDebug::IsEnabled() { return bCapabilityDebugEnabled; }

FString CapabilityDebug::GetFilter() { return GCapabilityDebugFilter; }

void CapabilityDebug::SetFilter(const FString& InFilter) { GCapabilityDebugFilter = InFilter.TrimStartAndEnd(); }

bool CapabilityDebug::PassesFilter(const FCapabilityDebugRow& Row)
{
	if (GCapabilityDebugFilter.IsEmpty())
	{
		return true;
	}
	return Row.OwnerName.Contains(GCapabilityDebugFilter) || Row.DebugCategory.Contains(GCapabilityDebugFilter) ||
		Row.ClassName.Contains(GCapabilityDebugFilter);
}

FCapabilityDebugSnapshot CapabilityDebug::Collect(const UWorld* World)
{
	FCapabilityDebugSnapshot Snapshot;
	Snapshot.Filter = GCapabilityDebugFilter;
	const UCapabilitySystem* System = World ? World->GetSubsystem<UCapabilitySystem>() : nullptr;
	if (!System)
	{
		return Snapshot;
	}

	Snapshot.FrameSerial = System->GetFrameSerial();
	const TArray<UBaseCapability*> Scheduled = System->GetScheduledCapabilities();
	Snapshot.Rows.Reserve(Scheduled.Num());
	for (const UBaseCapability* Capability : Scheduled)
	{
		if (IsValid(Capability) && !Capability->IsPendingRemoval())
		{
			Snapshot.Rows.Add(MakeRow(*Capability));
		}
	}
	return Snapshot;
}

void CapabilityDebug::Dump(const UWorld* World)
{
	const FCapabilityDebugSnapshot Snapshot = Collect(World);
	TArray<FString> Lines;
	for (const FCapabilityDebugRow& Row : Snapshot.Rows)
	{
		if (PassesFilter(Row))
		{
			Lines.Add(FormatRow(Row));
		}
	}

	UE_LOG(LogCapabilities, Log, TEXT("Capabilities dump: %d rows, frame serial %llu"), Lines.Num(), Snapshot.FrameSerial);
	for (const FString& Line : Lines)
	{
		UE_LOG(LogCapabilities, Log, TEXT("  %s"), *Line);
	}
}
