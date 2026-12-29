// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// The requirements layer (pull): ActivationRequiredTags, ActivationBlockedTags and ActivationQuery are checked against the
// component's published tags before ShouldActivate; bDeactivateWhenRequirementsLost ends an active capability in the first
// frame they fail. The verdict is cached per active-tags generation.

#include "CapabilitiesTestWorld.h"

#include "Capabilities/CapabilityDebug.h"
#include "Capabilities/CapabilityTagClaims.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

namespace CapRequirementsTests
{
	FGameplayTag ReqArmed() { return Tag(TEXT("CapTest.State.Armed")); }
	FGameplayTag ReqHealth() { return Tag(TEXT("CapTest.State.Health")); }
	FGameplayTag ReqDead() { return Tag(TEXT("CapTest.State.Health.Dead")); }

	/** One probe under test (order 1) and a publisher that ticks before it (order 0) and publishes Dead while active. */
	struct FRequirementsScene
	{
		FTestWorld W;
		ACapTestActor* Actor = nullptr;
		UCapProbeA* Publisher = nullptr;
		UCapProbeB* Probe = nullptr;
		UCapTestInstigator* Source = nullptr;

		FRequirementsScene()
		{
			Actor = W.Begin();
			Publisher = Add<UCapProbeA>(Actor);
			Publisher->Configure(ECapabilityTickGroup::Gameplay, 0, {});
			Publisher->PublishTagWhenActive = ReqDead();
			Probe = Add<UCapProbeB>(Actor);
			Probe->Configure(ECapabilityTickGroup::Gameplay, 1, {Tag(TEXT("CapTest.Action.Fire"))});
			FTestWorld::Finish(Actor);
			Source = NewObject<UCapTestInstigator>(GetTransientPackage());
		}

		UCapabilityComponent* Caps() const { return Actor->Caps; }

		const FCapabilityDebugRow* Row(const FCapabilityDebugSnapshot& Snapshot) const
		{
			const uint64 Order = Probe->GetRegisterOrder();
			return Snapshot.Rows.FindByPredicate([Order](const FCapabilityDebugRow& Row) { return Row.RegisterOrder == Order; });
		}
	};
}

using namespace CapRequirementsTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequirementsRequiredTest, "Capabilities.Core.Requirements.RequiredMissing", CapTests::Flags)
bool FCapTestsRequirementsRequiredTest::RunTest(const FString&)
{
	FRequirementsScene S;
	S.Probe->SetRequirements({ReqArmed()}, {}, false);
	S.Probe->bWant = true;
	S.W.Tick();
	TestFalse(TEXT("a missing required tag prevents the activation"), S.Probe->IsActive());
	TestEqual(TEXT("ShouldActivate is not asked while requirements fail"), S.Probe->ShouldActivateCalls, 0);
	TestFalse(TEXT("CouldActivate includes requirements"), S.Probe->CouldActivate());
	TestFalse(TEXT("requirements are not blockers"), S.Probe->IsBlockedByOthers());

	S.Caps()->AddActiveTag(ReqArmed(), S.Source);
	TestTrue(TEXT("CouldActivate follows the publication at once"), S.Probe->CouldActivate());
	S.W.Tick();
	TestTrue(TEXT("published: it activates"), S.Probe->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequirementsBlockedTagTest, "Capabilities.Core.Requirements.BlockedTagPresent", CapTests::Flags)
bool FCapTestsRequirementsBlockedTagTest::RunTest(const FString&)
{
	FRequirementsScene S;
	S.Probe->SetRequirements({}, {ReqHealth()}, false);
	S.Caps()->AddActiveTag(ReqDead(), S.Source);
	S.Probe->bWant = true;
	S.W.Tick();
	TestFalse(TEXT("an excluded parent tag is matched by a published child"), S.Probe->IsActive());
	S.Caps()->RemoveActiveTag(ReqDead(), S.Source);
	S.W.Tick();
	TestTrue(TEXT("activates once the child is gone"), S.Probe->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequirementsParentTest, "Capabilities.Core.Requirements.ParentMatching", CapTests::Flags)
bool FCapTestsRequirementsParentTest::RunTest(const FString&)
{
	FRequirementsScene S;
	S.Probe->SetRequirements({ReqHealth()}, {}, false);
	S.Probe->bWant = true;
	S.Caps()->AddActiveTag(ReqDead(), S.Source);
	S.W.Tick();
	TestTrue(TEXT("a required parent is met by a published child"), S.Probe->IsActive());
	S.Probe->bWant = false;
	S.W.Tick();
	S.Caps()->RemoveActiveTag(ReqDead(), S.Source);
	S.Caps()->AddActiveTag(ReqHealth(), S.Source);
	S.Probe->SetRequirements({ReqDead()}, {}, false);
	S.Probe->bWant = true;
	S.W.Tick();
	TestFalse(TEXT("a published parent does not meet a required child"), S.Probe->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequirementsQueryTest, "Capabilities.Core.Requirements.Query", CapTests::Flags)
bool FCapTestsRequirementsQueryTest::RunTest(const FString&)
{
	FRequirementsScene S;
	// "Armed and not Health": what blockers cannot express.
	S.Probe->SetActivationQuery(FGameplayTagQuery::BuildQuery(FGameplayTagQueryExpression().AllExprMatch()
		.AddExpr(FGameplayTagQueryExpression().AllTagsMatch().AddTag(ReqArmed()))
		.AddExpr(FGameplayTagQueryExpression().NoTagsMatch().AddTag(ReqHealth()))));
	S.Probe->bWant = true;
	S.W.Tick();
	TestFalse(TEXT("query fails without Armed"), S.Probe->IsActive());
	S.Caps()->AddActiveTag(ReqArmed(), S.Source);
	S.Caps()->AddActiveTag(ReqDead(), S.Source);
	S.W.Tick();
	TestFalse(TEXT("query fails with a child of Health published"), S.Probe->IsActive());
	S.Caps()->RemoveActiveTag(ReqDead(), S.Source);
	S.W.Tick();
	TestTrue(TEXT("query matches: Armed and nothing under Health"), S.Probe->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequirementsLostTest, "Capabilities.Core.Requirements.LostDeactivatesSameFrame", CapTests::Flags)
bool FCapTestsRequirementsLostTest::RunTest(const FString&)
{
	FRequirementsScene S;
	S.Probe->SetRequirements({}, {ReqDead()}, true);
	S.Probe->bWant = true;
	S.W.Tick();
	TestTrue(TEXT("active"), S.Probe->IsActive());
	const int32 TicksBefore = S.Probe->Ticks;

	S.Publisher->bWant = true; // ticks first and publishes Dead in OnActivated
	S.W.Tick();
	TestTrue(TEXT("publisher active"), S.Publisher->IsActive());
	TestFalse(TEXT("the capability ends in the frame an earlier capability published the excluded tag"), S.Probe->IsActive());
	TestEqual(TEXT("it got no TickActive in that frame"), S.Probe->Ticks, TicksBefore);
	TestTrue(TEXT("the reason is recorded"), S.Probe->LastDeactivationRequirementsLost());
	TestFalse(TEXT("not as a blocker"), S.Probe->LastDeactivationBlocked());

	S.W.Tick();
	TestFalse(TEXT("and it stays down while the tag is published (bWant is still set)"), S.Probe->IsActive());
	S.Publisher->bWant = false;
	S.W.Tick();
	S.W.Tick();
	TestTrue(TEXT("back once the tag is released"), S.Probe->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequirementsNotLostTest, "Capabilities.Core.Requirements.LostKeepsActiveWhenUnset", CapTests::Flags)
bool FCapTestsRequirementsNotLostTest::RunTest(const FString&)
{
	FRequirementsScene S;
	S.Probe->SetRequirements({}, {ReqDead()}, false);
	S.Probe->bWant = true;
	S.W.Tick();
	S.Caps()->AddActiveTag(ReqDead(), S.Source);
	S.W.Tick();
	TestTrue(TEXT("without bDeactivateWhenRequirementsLost requirements only gate activation"), S.Probe->IsActive());
	S.Probe->bWant = false;
	S.W.Tick();
	S.Probe->bWant = true;
	S.W.Tick();
	TestFalse(TEXT("but a new activation waits for them"), S.Probe->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequirementsSleepingTest, "Capabilities.Core.Requirements.Sleeping", CapTests::Flags)
bool FCapTestsRequirementsSleepingTest::RunTest(const FString&)
{
	FRequirementsScene S;
	S.Probe->SetRequirements({ReqArmed()}, {}, false);
	S.Probe->SetRequestOnly(true);
	S.Probe->bUseRequest = true;
	S.W.Tick();
	TestTrue(TEXT("request-only: asleep while idle"), S.Probe->IsSleeping());

	S.Probe->RequestActivation();
	S.W.Tick();
	TestFalse(TEXT("a request whose requirements fail does not activate"), S.Probe->IsActive());
	TestEqual(TEXT("ShouldActivate is not asked"), S.Probe->ShouldActivateCalls, 0);
	TestTrue(TEXT("and it sleeps again"), S.Probe->IsSleeping());

	S.Caps()->AddActiveTag(ReqArmed(), S.Source);
	S.W.Tick();
	TestTrue(TEXT("a publication does not wake it"), S.Probe->IsSleeping());
	TestFalse(TEXT("the expired request never fires late"), S.Probe->IsActive());

	S.Probe->RequestActivation();
	S.W.Tick();
	TestTrue(TEXT("the next request activates"), S.Probe->IsActive());

	FRequirementsScene P;
	P.Probe->SetRequirements({ReqArmed()}, {}, false);
	P.Probe->SetPollInterval(10.0f * Dt); // 0.6.7: ten capability frames at this delta
	P.Probe->bWant = true;
	P.W.Tick(); // poll frame: requirements fail
	P.Caps()->AddActiveTag(ReqArmed(), P.Source);
	P.W.Tick();
	TestFalse(TEXT("a polled capability checks requirements only on its poll frames"), P.Probe->IsActive());
	TestTrue(TEXT("a publication does not end its doze (requirement tags wake only bSleepsUntilWoken)"), P.Probe->IsDozing());
	P.W.Tick(9);
	TestTrue(TEXT("and activates on the next one"), P.Probe->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequirementsCacheTest, "Capabilities.Core.Requirements.CacheInvalidatedOnPublishEdge", CapTests::Flags)
bool FCapTestsRequirementsCacheTest::RunTest(const FString&)
{
	FRequirementsScene S;
	S.Probe->SetRequirements({ReqArmed()}, {}, false);
	const FCapabilityTagClaims& Claims = S.Caps()->GetClaims();
	TestFalse(TEXT("unmet"), S.Probe->MeetsActivationRequirements());

	const uint32 G0 = Claims.ActiveGeneration();
	S.Caps()->AddActiveTag(ReqArmed(), S.Source);
	const uint32 G1 = Claims.ActiveGeneration();
	TestNotEqual(TEXT("a rising edge bumps the generation"), G0, G1);
	TestTrue(TEXT("the cached verdict follows the edge"), S.Probe->MeetsActivationRequirements());

	UCapTestInstigator* Second = NewObject<UCapTestInstigator>(GetTransientPackage());
	S.Caps()->AddActiveTag(ReqArmed(), Second);
	TestEqual(TEXT("a second claimant is not an edge"), Claims.ActiveGeneration(), G1);
	S.Caps()->RemoveActiveTag(ReqArmed(), S.Source);
	TestEqual(TEXT("nor is the release of one of two claims"), Claims.ActiveGeneration(), G1);
	TestTrue(TEXT("still met"), S.Probe->MeetsActivationRequirements());

	S.Caps()->RemoveActiveTag(ReqArmed(), Second);
	TestNotEqual(TEXT("the falling edge bumps it"), Claims.ActiveGeneration(), G1);
	TestFalse(TEXT("and the verdict follows"), S.Probe->MeetsActivationRequirements());

	const uint32 BlockGeneration = Claims.Generation();
	S.Caps()->AddActiveTag(ReqArmed(), S.Source);
	TestEqual(TEXT("publishing leaves the blocker generation alone"), Claims.Generation(), BlockGeneration);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsRequirementsDebugTest, "Capabilities.Core.Requirements.DebugColumn", CapTests::Flags)
bool FCapTestsRequirementsDebugTest::RunTest(const FString&)
{
	FRequirementsScene S;
	S.Probe->SetRequirements({ReqArmed()}, {ReqHealth()}, false);
	S.Caps()->AddActiveTag(ReqDead(), S.Source);
	S.W.Tick();
	FCapabilityDebugSnapshot Snapshot = CapabilityDebug::Collect(S.W.World);
	const FCapabilityDebugRow* Row = S.Row(Snapshot);
	if (!TestNotNull(TEXT("row"), Row))
	{
		return false;
	}
	TestEqual(TEXT("explains what fails"), Row->Requirements, FString(TEXT("missing:CapTest.State.Armed present:CapTest.State.Health")));
	TestFalse(TEXT("verdict"), Row->bRequirementsMet);
	TestTrue(TEXT("requirements do not show as blockers"), Row->bCouldActivate);

	S.Caps()->RemoveActiveTag(ReqDead(), S.Source);
	S.Caps()->AddActiveTag(ReqArmed(), S.Source);
	Snapshot = CapabilityDebug::Collect(S.W.World);
	Row = S.Row(Snapshot);
	TestEqual(TEXT("met"), Row ? Row->Requirements : FString(), FString(TEXT("met")));
	TestTrue(TEXT("verdict met"), Row && Row->bRequirementsMet);

	const FCapabilityDebugRow* Publisher = Snapshot.Rows.FindByPredicate([&S](const FCapabilityDebugRow& R) { return R.RegisterOrder == S.Publisher->GetRegisterOrder(); });
	TestEqual(TEXT("no requirements: '-'"), Publisher ? Publisher->Requirements : FString(), FString(TEXT("-")));
	return true;
}

#endif
