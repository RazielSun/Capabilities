// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// Capabilities.Demo.*: the demo arena and pawn in a throwaway world, driven through the seams its keys use (the input
// snapshot and RequestCapability) with fixed capability frames. The engine never ticks here, so the character does not
// move: walking onto the pad and real jumps are covered by `capdemo.Tour` in a game, not by these specs.

#include "CapDemoActionCapabilities.h"
#include "CapDemoArena.h"
#include "CapDemoCharacter.h"
#include "CapDemoMovementCapabilities.h"
#include "CapDemoShapes.h"
#include "CapDemoStunPad.h"
#include "CapDemoTags.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityDebug.h"
#include "Capabilities/CapabilityInputComponent.h"
#include "Capabilities/CapabilityTestWorld.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerStart.h"
#include "InputActionValue.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, CapabilitiesDemoTests)

#if WITH_DEV_AUTOMATION_TESTS

namespace CapDemoTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** The arena (no lights) and the pawn, grounded, after one capability frame. */
	struct FDemoScene
	{
		FCapabilityTestWorld W{FName(TEXT("CapDemoTestWorld"))};
		ACapDemoArena* Arena = nullptr;
		ACapDemoCharacter* Pawn = nullptr;

		FDemoScene()
		{
			Arena = W.SpawnDeferred<ACapDemoArena>();
			Arena->bSpawnLighting = false;
			FCapabilityTestWorld::FinishSpawning(Arena);
			Pawn = W.Spawn<ACapDemoCharacter>();
			Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
			W.Tick();
		}

		UCapabilityComponent* Caps() const { return Pawn->GetCapabilities(); }
		template <typename T> T* Find() const { return Caps()->FindCapability<T>(); }
		template <typename T> bool IsActive() const { return Caps()->IsCapabilityActive(T::StaticClass()); }
		template <typename T> void Request(int32 Frames = 1) const { Caps()->RequestCapability<T>(); W.Tick(Frames); }
		void Seconds(float Time) const { W.Tick(FMath::CeilToInt(Time * 60.0f)); }

		void Sprint(bool bHeld) const
		{
			UCapabilityInputComponent* Input = Pawn->GetCapabilityInput();
			if (bHeld)
			{
				Input->HandleInputStarted(FInputActionValue(true), CapDemoTags::Input_Sprint);
				Input->HandleInputTriggered(FInputActionValue(true), CapDemoTags::Input_Sprint);
			}
			else
			{
				Input->HandleInputStopped(FInputActionValue(false), CapDemoTags::Input_Sprint);
			}
		}

		/** The capability's line in the `showdebug capabilities` text. */
		FString Line(const TCHAR* ClassName) const
		{
			for (const FCapabilityDebugTextLine& Text : CapabilityDebug::MakeTextLines(CapabilityDebug::CollectActor(Pawn)))
			{
				if (Text.Text.Contains(FString::Printf(TEXT(" %s "), ClassName)))
				{
					return Text.Text.TrimStartAndEnd();
				}
			}
			return FString();
		}
	};
}

using namespace CapDemoTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapDemoArenaTest, "Capabilities.Demo.Arena", CapDemoTests::Flags)
bool FCapDemoArenaTest::RunTest(const FString&)
{
	FDemoScene S;
	TArray<UStaticMeshComponent*> Shapes;
	S.Arena->GetComponents(Shapes);
	TestEqual(TEXT("floor, four walls and the jump block"), Shapes.Num(), 6);
	TestTrue(TEXT("every shape has an engine basic shape"), Shapes.Num() > 0 && !Shapes.ContainsByPredicate(
		[](const UStaticMeshComponent* C) { return C->GetStaticMesh() == nullptr; }));
	TestNotNull(TEXT("player start"), S.Arena->GetPlayerStart());
	TestNotNull(TEXT("stun pad"), S.Arena->GetStunPad());
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	FLinearColor Color;
	TestTrue(TEXT("the basic shape material has the Color parameter"),
		Base && Base->GetVectorParameterValue(FHashedMaterialParameterInfo(CapDemoShapes::ColorParameter), Color));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapDemoCompositionTest, "Capabilities.Demo.Composition", CapDemoTests::Flags)
bool FCapDemoCompositionTest::RunTest(const FString&)
{
	FDemoScene S;
	TestEqual(TEXT("seven capabilities"), S.Caps()->GetCapabilities().Num(), 7);
	TestTrue(TEXT("Ground publishes Grounded"), S.Caps()->HasActiveTag(CapDemoTags::State_Grounded));
	TestTrue(TEXT("Move is always on"), S.IsActive<UCapDemoMoveCapability>());
	TestTrue(TEXT("Dash sleeps"), S.Find<UCapDemoDashCapability>()->IsSleeping());
	TestTrue(TEXT("Jump sleeps"), S.Find<UCapDemoJumpCapability>()->IsSleeping());
	TestTrue(TEXT("Stun sleeps"), S.Find<UCapDemoStunCapability>()->IsSleeping());
	TestTrue(TEXT("showdebug: Emote is a sleeping line"), S.Line(TEXT("CapDemoEmoteCapability")).StartsWith(TEXT("sleeping")));
	TestTrue(TEXT("showdebug: Move is an active line"), S.Line(TEXT("CapDemoMoveCapability")).StartsWith(TEXT("active")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapDemoSprintTest, "Capabilities.Demo.Sprint.HeldInput", CapDemoTests::Flags)
bool FCapDemoSprintTest::RunTest(const FString&)
{
	FDemoScene S;
	const float Walk = S.Pawn->GetCharacterMovement()->MaxWalkSpeed;
	S.Sprint(true);
	S.W.Tick();
	TestTrue(TEXT("active while held"), S.IsActive<UCapDemoSprintCapability>());
	TestTrue(TEXT("publishes Sprinting"), S.Caps()->HasActiveTag(CapDemoTags::State_Sprinting));
	TestEqual(TEXT("sprint speed"), S.Pawn->GetCharacterMovement()->MaxWalkSpeed, S.Find<UCapDemoSprintCapability>()->SprintSpeed);
	S.W.Tick(30);
	TestTrue(TEXT("still active while still held"), S.IsActive<UCapDemoSprintCapability>());
	S.Sprint(false);
	S.W.Tick();
	TestFalse(TEXT("stops on release"), S.IsActive<UCapDemoSprintCapability>());
	TestEqual(TEXT("walk speed restored"), S.Pawn->GetCharacterMovement()->MaxWalkSpeed, Walk);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapDemoDashTest, "Capabilities.Demo.Dash.OwnBlock", CapDemoTests::Flags)
bool FCapDemoDashTest::RunTest(const FString&)
{
	FDemoScene S;
	S.Sprint(true);
	S.W.Tick();
	// Dash (ActionMovement) runs after Move and Sprint (Movement): they see its block in the next frame.
	S.Request<UCapDemoDashCapability>(2);
	UCapDemoDashCapability* Dash = S.Find<UCapDemoDashCapability>();
	TestTrue(TEXT("dash active"), Dash->IsActive());
	TestTrue(TEXT("dash blocks CapDemo.Capability.Movement"), S.Caps()->IsBlocked(CapDemoTags::Movement));
	TestFalse(TEXT("its own block does not block the dash"), Dash->IsBlockedByOthers());
	TestFalse(TEXT("the block ended Sprint"), S.IsActive<UCapDemoSprintCapability>());
	TestFalse(TEXT("the block ended Move"), S.IsActive<UCapDemoMoveCapability>());
	TestTrue(TEXT("showdebug: Sprint is a blocked line naming the dash"),
		S.Line(TEXT("CapDemoSprintCapability")).StartsWith(TEXT("blocked")) && S.Line(TEXT("CapDemoSprintCapability")).Contains(TEXT("CapDemoDashCapability")));
	S.Seconds(Dash->Duration + 0.05f);
	TestFalse(TEXT("dash over"), Dash->IsActive());
	TestTrue(TEXT("dash sleeps again"), Dash->IsSleeping());
	TestTrue(TEXT("Sprint resumes, still held"), S.IsActive<UCapDemoSprintCapability>());
	TestTrue(TEXT("Move resumes"), S.IsActive<UCapDemoMoveCapability>());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapDemoStunTest, "Capabilities.Demo.Stun.BlocksMovement", CapDemoTests::Flags)
bool FCapDemoStunTest::RunTest(const FString&)
{
	FDemoScene S;
	TestTrue(TEXT("the pad requests the stun"), S.Arena->GetStunPad()->Stun(S.Pawn));
	S.W.Tick(2); // Stun (Gameplay) runs after Move (Movement): Move sees the block in the next frame
	TestTrue(TEXT("stunned"), S.Caps()->HasActiveTag(CapDemoTags::State_Stunned));
	TestFalse(TEXT("Move blocked"), S.IsActive<UCapDemoMoveCapability>());
	S.Request<UCapDemoDashCapability>();
	TestFalse(TEXT("dash refused while stunned"), S.IsActive<UCapDemoDashCapability>());
	S.Request<UCapDemoJumpCapability>();
	TestFalse(TEXT("jump refused while stunned"), S.Pawn->bPressedJump);
	TestTrue(TEXT("showdebug: Dash is a blocked line naming the stun"), S.Line(TEXT("CapDemoDashCapability")).Contains(TEXT("CapDemoStunCapability")));
	S.Seconds(S.Find<UCapDemoStunCapability>()->Duration + 0.05f);
	TestFalse(TEXT("stun over"), S.Caps()->HasActiveTag(CapDemoTags::State_Stunned));
	TestTrue(TEXT("Move back"), S.IsActive<UCapDemoMoveCapability>());
	S.Request<UCapDemoDashCapability>();
	TestTrue(TEXT("dash after the stun"), S.IsActive<UCapDemoDashCapability>());
	TestFalse(TEXT("the pad ignores an actor without capabilities"), S.Arena->GetStunPad()->Stun(S.Arena));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapDemoStunEndsDashTest, "Capabilities.Demo.Stun.EndsDash", CapDemoTests::Flags)
bool FCapDemoStunEndsDashTest::RunTest(const FString&)
{
	FDemoScene S;
	S.Request<UCapDemoDashCapability>();
	UCapDemoDashCapability* Dash = S.Find<UCapDemoDashCapability>();
	TestTrue(TEXT("dash active"), Dash->IsActive());
	S.Request<UCapDemoStunCapability>(2);
	TestFalse(TEXT("someone else's block ends the dash"), Dash->IsActive());
	TestTrue(TEXT("ended as blocked"), Dash->GetDeactivationParams().bBlocked);
	TestFalse(TEXT("the dash's claim is gone"), S.Caps()->HasActiveTag(CapDemoTags::State_Dashing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapDemoEmoteSleepTest, "Capabilities.Demo.Emote.SleepsAndWakes", CapDemoTests::Flags)
bool FCapDemoEmoteSleepTest::RunTest(const FString&)
{
	FDemoScene S;
	UCapDemoEmoteCapability* Emote = S.Find<UCapDemoEmoteCapability>();
	TestTrue(TEXT("asleep before a request"), Emote->IsSleeping());
	S.W.Tick(60);
	TestTrue(TEXT("still asleep a second later"), Emote->IsSleeping());
	S.Request<UCapDemoEmoteCapability>();
	TestTrue(TEXT("woken and active"), Emote->IsActive() && !Emote->IsSleeping());
	TestTrue(TEXT("publishes Emoting"), S.Caps()->HasActiveTag(CapDemoTags::State_Emoting));
	S.Seconds(Emote->Duration + 0.05f);
	TestFalse(TEXT("over"), Emote->IsActive());
	TestTrue(TEXT("asleep again"), Emote->IsSleeping());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapDemoEmoteRequirementsTest, "Capabilities.Demo.Emote.Requirements", CapDemoTests::Flags)
bool FCapDemoEmoteRequirementsTest::RunTest(const FString&)
{
	FDemoScene S;
	UCapDemoEmoteCapability* Emote = S.Find<UCapDemoEmoteCapability>();
	S.Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
	S.W.Tick();
	TestFalse(TEXT("Grounded withdrawn in the air"), S.Caps()->HasActiveTag(CapDemoTags::State_Grounded));
	S.Request<UCapDemoEmoteCapability>();
	TestFalse(TEXT("emote refused in the air"), Emote->IsActive());
	TestTrue(TEXT("showdebug: unmet, missing Grounded"), S.Line(TEXT("CapDemoEmoteCapability")).Contains(TEXT("missing:CapDemo.State.Grounded")));
	S.Pawn->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	S.Request<UCapDemoStunCapability>();
	S.Request<UCapDemoEmoteCapability>();
	TestFalse(TEXT("emote refused while stunned"), Emote->IsActive());
	TestTrue(TEXT("showdebug: Stunned present"), S.Line(TEXT("CapDemoEmoteCapability")).Contains(TEXT("present:CapDemo.State.Stunned")));
	S.Seconds(S.Find<UCapDemoStunCapability>()->Duration + 0.05f);
	S.Request<UCapDemoEmoteCapability>();
	TestTrue(TEXT("emote once grounded and not stunned"), Emote->IsActive());
	S.Request<UCapDemoStunCapability>();
	TestFalse(TEXT("a stun ends the emote"), Emote->IsActive());
	TestTrue(TEXT("ended as requirements lost"), Emote->GetDeactivationParams().bRequirementsLost);
	return true;
}

#endif
