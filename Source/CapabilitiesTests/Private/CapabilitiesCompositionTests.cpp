// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// Composition rules (constructor helpers, requests never compose) and the shared input state of
// UCapabilityInputComponent: edges, consumption, axes and a bound pulse reaching its capability.

#include "CapabilitiesTestWorld.h"

#include "EnhancedInputComponent.h"
#include "InputAction.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsAuthoringHelpersTest, "Capabilities.Core.Authoring.ConstructorHelpers", CapTests::Flags)
bool FCapTestsAuthoringHelpersTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin(ACapTestAuthoredActor::StaticClass());
	FTestWorld::Finish(Actor);
	UCapProbeA* Default = Actor->Caps->FindCapability<UCapProbeA>();
	UCapProbeB* Configured = Actor->Caps->FindCapability<UCapProbeB>();
	TestNotNull(TEXT("AddDefaultCapability: created at BeginPlay"), Default);
	if (!TestNotNull(TEXT("CreateDefaultCapability: composed"), Configured))
	{
		return false;
	}
	TestTrue(TEXT("the configured instance is owned by the component"), Configured->GetOuter() == Actor->Caps);
	TestEqual(TEXT("and keeps its constructor settings"), Configured->RequestHold, ACapTestAuthoredActor::ConfiguredHold);
	TestEqual(TEXT("one instance each"), Actor->Caps->GetCapabilities().Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsAuthoringRequestTest, "Capabilities.Core.Authoring.RequestNeverAdds", CapTests::Flags)
bool FCapTestsAuthoringRequestTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	AddExpectedMessage(TEXT("Cannot request missing capability"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("requesting an uncomposed class fails"), Actor->Caps->RequestCapability<UCapProbeA>());
	TestNull(TEXT("and does not compose it"), Actor->Caps->FindCapability<UCapProbeA>());
	TestTrue(TEXT("composition stays empty"), Actor->Caps->GetCapabilities().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsInputPulseTest, "Capabilities.Core.InputState.BoundPulseRequestsCapability", CapTests::Flags)
bool FCapTestsInputPulseTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Probe = Add<UCapProbeA>(Actor);
	Probe->bUseRequest = true;
	FTestWorld::Finish(Actor);
	UEnhancedInputComponent* Enhanced = NewObject<UEnhancedInputComponent>(Actor);
	UInputAction* Action = NewObject<UInputAction>(GetTransientPackage());
	TArray<FCapabilityInputBinding> Pulses;
	Pulses.Add({Action, ETriggerEvent::Started, UCapProbeA::StaticClass()});
	Actor->Input->BindInput(Enhanced, Pulses, TArray<FCapabilityInputStateBinding>());
	if (!TestEqual(TEXT("one event binding"), Enhanced->GetActionEventBindings().Num(), 1))
	{
		return false;
	}
	FEnhancedInputActionEventBinding& Binding = *Enhanced->GetActionEventBindings()[0];
	TestTrue(TEXT("on the row's action"), Binding.GetAction() == Action);
	TestTrue(TEXT("and trigger event"), Binding.GetTriggerEvent() == ETriggerEvent::Started);

	Binding.Execute(FInputActionInstance(Action));
	W.Tick();
	TestEqual(TEXT("the pulse requests the composed capability"), Probe->Activations, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsInputStateEdgesTest, "Capabilities.Core.InputState.SharedActionEdge", CapTests::Flags)
bool FCapTestsInputStateEdgesTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	UCapabilityInputComponent* Input = Actor->Input;
	const FGameplayTag Jump = Tag(TEXT("CapTest.Input.Jump"));

	Input->RecordStarted(Jump, FInputActionValue(true));
	TestTrue(TEXT("held at once"), Input->IsActioning(Jump));
	TestFalse(TEXT("the edge waits for the next frame"), Input->WasActionStarted(Jump));
	W.System()->TickCapabilities(0.1f);
	TestTrue(TEXT("edge visible for the frame"), Input->WasActionStarted(Jump));
	TestTrue(TEXT("consumed once"), Input->ConsumeAction(Jump, Input));
	TestFalse(TEXT("consumed edge hidden"), Input->WasActionStarted(Jump));
	TestFalse(TEXT("a second consume loses"), Input->ConsumeAction(Jump, Input));

	Input->RecordStopped(Jump, FInputActionValue(false));
	W.System()->TickCapabilities(0.1f);
	TestTrue(TEXT("stopped edge"), Input->WasActionStopped(Jump));
	TestFalse(TEXT("released"), Input->IsActioning(Jump));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsInputStateAxisTest, "Capabilities.Core.InputState.AxisPersistsUntilReset", CapTests::Flags)
bool FCapTestsInputStateAxisTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	UCapabilityInputComponent* Input = Actor->Input;
	const FGameplayTag Move = Tag(TEXT("CapTest.Input.Move"));
	const FVector2D Expected(0.25, -0.75);

	Input->RecordTriggered(Move, FInputActionValue(Expected));
	TestTrue(TEXT("2D value stored"), Input->GetAxis2D(Move).Equals(Expected));
	TestEqual(TEXT("a 1D read of a 2D value is zero"), Input->GetAxis1D(Move), 0.0f);
	Input->ResetInput();
	TestTrue(TEXT("reset clears it"), Input->GetAxis2D(Move).IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsInputConsumptionTest, "Capabilities.Core.InputState.FirstConsumerWins", CapTests::Flags)
bool FCapTestsInputConsumptionTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* First = Add<UCapProbeA>(Actor);
	UCapProbeB* Second = Add<UCapProbeB>(Actor);
	const FGameplayTag Jump = Tag(TEXT("CapTest.Input.Jump"));
	First->ConsumeInputTag = Jump;
	Second->ConsumeInputTag = Jump;
	FTestWorld::Finish(Actor);

	Actor->Input->RecordStarted(Jump, FInputActionValue(true));
	W.System()->TickCapabilities(0.1f);
	TestEqual(TEXT("the earlier capability takes the shared edge"), First->Activations, 1);
	TestEqual(TEXT("the later one sees it consumed"), Second->Activations, 0);
	return true;
}

#endif
