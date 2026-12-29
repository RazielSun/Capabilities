// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// The Enhanced Input binder of UCapabilityInputComponent: rows bound, incomplete rows skipped, the host filter, pulses.

#include "CapabilitiesTestWorld.h"

#include "EnhancedInputComponent.h"
#include "InputAction.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsBinderRowsTest, "Capabilities.Core.InputBinder.Rows", CapTests::Flags)
bool FCapTestsBinderRowsTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	UEnhancedInputComponent* Enhanced = NewObject<UEnhancedInputComponent>(Actor);
	UInputAction* Jump = NewObject<UInputAction>(GetTransientPackage());

	TArray<FCapabilityInputBinding> Pulses;
	Pulses.Add({Jump, ETriggerEvent::Started, UCapProbeA::StaticClass()});
	Pulses.Add({nullptr, ETriggerEvent::Started, UCapProbeA::StaticClass()});
	TArray<FCapabilityInputStateBinding> States;
	States.Add({Jump, Tag(TEXT("CapTest.Input.Jump"))});
	States.Add({Jump, FGameplayTag()});

	AddExpectedMessage(TEXT("incomplete capability input binding"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedMessage(TEXT("incomplete capability input-state binding"), EAutomationExpectedErrorFlags::Contains, 1);
	Actor->Input->BindInput(Enhanced, Pulses, States);
	TestEqual(TEXT("one pulse event and four state events (Started, Triggered, Completed, Canceled)"),
		Enhanced->GetActionEventBindings().Num(), 5);

	AddExpectedMessage(TEXT("needs Enhanced Input"), EAutomationExpectedErrorFlags::Contains, 1);
	Actor->Input->BindInput(nullptr, Pulses, States);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsBinderFilterTest, "Capabilities.Core.InputBinder.Filter", CapTests::Flags)
bool FCapTestsBinderFilterTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Actor);
	Probe->Configure(ECapabilityTickGroup::Gameplay, 0, {});
	FTestWorld::Finish(Actor);
	const FGameplayTag Jump = Tag(TEXT("CapTest.Input.Jump"));

	bool bOpen = false;
	Actor->Input->SetInputFilter(FCapabilityInputFilter::CreateLambda([&bOpen](FGameplayTag, TSubclassOf<UBaseCapability>) { return bOpen; }));
	Actor->Input->HandleInputStarted(FInputActionValue(true), Jump);
	Actor->Input->HandleInputTriggered(FInputActionValue(true), Jump);
	TestFalse(TEXT("a closed filter drops the started edge"), Actor->Input->IsActioning(Jump));
	TestEqual(TEXT("and routes nothing"), Probe->Inputs, 0);

	bOpen = true;
	Actor->Input->HandleInputStarted(FInputActionValue(true), Jump);
	Actor->Input->HandleInputTriggered(FInputActionValue(true), Jump);
	TestTrue(TEXT("an open filter records"), Actor->Input->IsActioning(Jump));
	TestEqual(TEXT("and routes the triggered value"), Probe->Inputs, 1);

	bOpen = false;
	Actor->Input->HandleInputStopped(FInputActionValue(false), Jump);
	TestFalse(TEXT("a stop passes a closed filter: nothing stays held"), Actor->Input->IsActioning(Jump));
	return true;
}

#endif
