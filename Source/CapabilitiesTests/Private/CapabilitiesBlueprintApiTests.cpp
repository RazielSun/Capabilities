// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// The Blueprint read-only surface of UCapabilityComponent (called through reflection, as a Blueprint graph does), the
// runtime Blueprint drift warning, and the public test fixture.

#include "CapabilitiesTestWorld.h"

#include "Capabilities/CapabilityComposition.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/KismetEditorUtilities.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

namespace CapBlueprintApiTests
{
	/** Calls a one-argument pure function by reflection and returns its bool result. */
	template <typename TArg>
	bool CallPure(FAutomationTestBase& Test, UObject* Target, FName FunctionName, FName ArgName, const TArg& Arg)
	{
		UFunction* Function = Target->FindFunction(FunctionName);
		if (!Test.TestNotNull(*FString::Printf(TEXT("%s is reflected"), *FunctionName.ToString()), Function))
		{
			return false;
		}
		Test.TestTrue(*FString::Printf(TEXT("%s is BlueprintPure"), *FunctionName.ToString()), Function->HasAllFunctionFlags(FUNC_BlueprintPure | FUNC_BlueprintCallable));
		TArray<uint8> Params;
		Params.SetNumZeroed(Function->ParmsSize);
		Function->InitializeStruct(Params.GetData());
		*Function->FindPropertyByName(ArgName)->ContainerPtrToValuePtr<TArg>(Params.GetData()) = Arg;
		Target->ProcessEvent(Function, Params.GetData());
		const bool bResult = *CastFieldChecked<FBoolProperty>(Function->GetReturnProperty())->ContainerPtrToValuePtr<bool>(Params.GetData());
		Function->DestroyStruct(Params.GetData());
		return bResult;
	}
}

using namespace CapBlueprintApiTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsBlueprintReadTest, "Capabilities.Core.BlueprintApi.PureQueries", CapTests::Flags)
bool FCapTestsBlueprintReadTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Dash = Add<UCapProbeA>(Actor);
	FTestWorld::Finish(Actor);
	UObject* Instigator = NewObject<UCapTestInstigator>(GetTransientPackage());
	UCapabilityComponent* Caps = Actor->Caps;

	TestFalse(TEXT("HasActiveTag before"), CallPure(*this, Caps, TEXT("HasActiveTag"), TEXT("Tag"), Tag(TEXT("CapTest.State.Move"))));
	Caps->AddActiveTag(Tag(TEXT("CapTest.State.Move.Dashing")), Instigator);
	TestTrue(TEXT("HasActiveTag sees a published child"), CallPure(*this, Caps, TEXT("HasActiveTag"), TEXT("Tag"), Tag(TEXT("CapTest.State.Move"))));
	Caps->RemoveActiveTag(Tag(TEXT("CapTest.State.Move.Dashing")), Instigator);

	Caps->BlockCapabilities(Tag(TEXT("CapTest.Move")), Instigator);
	TestTrue(TEXT("IsBlocked by a parent block"), CallPure(*this, Caps, TEXT("IsBlocked"), TEXT("Tag"), Tag(TEXT("CapTest.Move.Dash"))));
	Caps->UnblockCapabilities(Tag(TEXT("CapTest.Move")), Instigator);
	TestFalse(TEXT("IsBlocked after release"), CallPure(*this, Caps, TEXT("IsBlocked"), TEXT("Tag"), Tag(TEXT("CapTest.Move.Dash"))));

	const TSubclassOf<UBaseCapability> DashClass = UCapProbeA::StaticClass();
	const TSubclassOf<UBaseCapability> ProbeBase = UCapProbe::StaticClass();
	TestFalse(TEXT("IsCapabilityActive while idle"), CallPure(*this, Caps, TEXT("IsCapabilityActive"), TEXT("CapabilityClass"), DashClass));
	Dash->bWant = true;
	W.Tick();
	TestTrue(TEXT("IsCapabilityActive exact class"), CallPure(*this, Caps, TEXT("IsCapabilityActive"), TEXT("CapabilityClass"), DashClass));
	TestTrue(TEXT("IsCapabilityActive by base class"), CallPure(*this, Caps, TEXT("IsCapabilityActive"), TEXT("CapabilityClass"), ProbeBase));
	TestFalse(TEXT("IsCapabilityActive for a class not composed"), Caps->IsCapabilityActive(UCapProbeC::StaticClass()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsBlueprintEdgesTest, "Capabilities.Core.BlueprintApi.ActiveTagEvent", CapTests::Flags)
bool FCapTestsBlueprintEdgesTest::RunTest(const FString&)
{
	UCapTestTagListener* Listener = NewObject<UCapTestTagListener>(GetTransientPackage());
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	const FProperty* Property = UCapabilityComponent::StaticClass()->FindPropertyByName(TEXT("OnActiveTagChangedBP"));
	TestTrue(TEXT("the event is BlueprintAssignable"), Property && Property->HasAnyPropertyFlags(CPF_BlueprintAssignable));

	UObject* Instigator = NewObject<UCapTestInstigator>(GetTransientPackage());
	const FGameplayTag Busy = Tag(TEXT("CapTest.State.Busy"));
	Actor->Caps->AddActiveTag(Busy, Instigator); // nothing bound yet: no Blueprint edge recorded anywhere
	Actor->Caps->RemoveActiveTag(Busy, Instigator);
	Actor->Caps->OnActiveTagChangedBP.AddDynamic(Listener, &UCapTestTagListener::OnTagChanged);
	Actor->Caps->AddActiveTag(Busy, Instigator);
	Actor->Caps->AddActiveTag(Busy, Actor); // a second claim: no edge
	Actor->Caps->RemoveActiveTag(Busy, Instigator);
	Actor->Caps->RemoveActiveTag(Busy, Actor);
	if (TestEqual(TEXT("rising and falling edge only"), Listener->Edges.Num(), 2))
	{
		TestTrue(TEXT("rising on the tag"), Listener->Edges[0].Key == Busy && Listener->Edges[0].Value);
		TestFalse(TEXT("then falling"), Listener->Edges[1].Value);
	}
	Actor->Caps->OnActiveTagChangedBP.RemoveAll(Listener);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsPublicFixtureTest, "Capabilities.Core.TestWorld.PublicFixture", CapTests::Flags)
bool FCapTestsPublicFixtureTest::RunTest(const FString&)
{
	FCapabilityTestWorld W;
	ACapTestActor* Actor = W.SpawnDeferred<ACapTestActor>();
	UCapProbeA* Probe = Cast<UCapProbeA>(Actor->Caps->AddCapability(UCapProbeA::StaticClass()));
	Probe->bWant = true;
	FCapabilityTestWorld::FinishSpawning(Actor);
	W.Tick(3, 0.5f);
	TestTrue(TEXT("active"), Probe->IsActive());
	TestEqual(TEXT("fixed deltas"), Probe->GetActiveDuration(), 1.5f);
	ACapTestActor* Second = W.Spawn<ACapTestActor>();
	TestTrue(TEXT("Spawn begins play"), Second && Second->HasActorBegunPlay());
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsBlueprintDriftTest, "Capabilities.Core.BlueprintDrift.WarnsUnlessOmitted", CapTests::Flags)
bool FCapTestsBlueprintDriftTest::RunTest(const FString&)
{
	UPackage* Package = GetTransientPackage();
	const FName Name = MakeUniqueObjectName(Package, UBlueprint::StaticClass(), TEXT("CapDriftTestBlueprint"));
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(ACapTestAuthoredActor::StaticClass(), Package, Name, BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	UClass* Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
	if (!TestNotNull(TEXT("Blueprint class"), Class))
	{
		return false;
	}
	ACapTestActor* Defaults = Class->GetDefaultObject<ACapTestActor>();
	TestEqual(TEXT("a fresh Blueprint composes what its parent does"), CapabilityComposition::FindDroppedNative(*Defaults).Num(), 0);

	// The saved arrays of a Blueprint older than the C++ composition: both native capabilities missing.
	Defaults->Caps->InstancedCapabilities.Reset();
	Defaults->Caps->DefaultCapabilities.Reset();
	TestEqual(TEXT("both dropped capabilities found"), CapabilityComposition::FindDroppedNative(*Defaults).Num(), 2);
	{
		FTestWorld W;
		AddExpectedMessage(TEXT("which its native class does"), EAutomationExpectedErrorFlags::Contains, 2);
		W.Finish(W.Begin(Class));
	}

	Defaults->Caps->OmittedNativeCapabilities = {UCapProbeA::StaticClass(), UCapProbeB::StaticClass()};
	TestEqual(TEXT("omitted on purpose: nothing reported"), CapabilityComposition::FindDroppedNative(*Defaults).Num(), 0);
	{
		FTestWorld W;
		ACapTestActor* Actor = W.Begin(Class);
		FTestWorld::Finish(Actor);
		TestNull(TEXT("and nothing composed"), Actor->Caps->FindCapability<UCapProbe>());
	}
	TestEqual(TEXT("a native actor is never compared"),
		CapabilityComposition::FindDroppedNative(*GetDefault<ACapTestAuthoredActor>()).Num(), 0);

	Blueprint->ClearFlags(RF_Public | RF_Standalone);
	Blueprint->MarkAsGarbage();
	Class->ClearFlags(RF_Public | RF_Standalone);
	return true;
}
#endif

#endif
