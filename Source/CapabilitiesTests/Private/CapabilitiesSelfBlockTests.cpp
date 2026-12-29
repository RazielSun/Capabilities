// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// Own claims never block their owner: a capability that blocks its own family (a dash tagged Move.Dash blocking Move)
// keeps its activation, bDeactivateWhenBlocked, routed input and debug row; someone else's claim still blocks it.

#include "CapabilitiesTestWorld.h"

#include "Capabilities/CapabilityDebug.h"
#include "Capabilities/CapabilityTagClaims.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

namespace CapSelfBlockTests
{
	/** A dash (Move.Dash) that blocks its parent family while active, and a sibling (Move) it holds down. */
	struct FDashScene
	{
		FTestWorld W;
		ACapTestActor* Actor = nullptr;
		UCapProbeA* Dash = nullptr;
		UCapProbeB* Walk = nullptr;
		UCapTestInstigator* Stun = nullptr;

		explicit FDashScene(bool bDeactivateWhenBlocked)
		{
			Actor = W.Begin();
			Dash = Add<UCapProbeA>(Actor);
			Dash->Configure(ECapabilityTickGroup::Movement, 0, {Tag(TEXT("CapTest.Move.Dash"))});
			Dash->BlockTagWhenActive = Tag(TEXT("CapTest.Move"));
			Dash->SetDeactivateWhenBlocked(bDeactivateWhenBlocked);
			Walk = Add<UCapProbeB>(Actor);
			Walk->Configure(ECapabilityTickGroup::Movement, 1, {Tag(TEXT("CapTest.Move"))});
			FTestWorld::Finish(Actor);
			Stun = NewObject<UCapTestInstigator>(GetTransientPackage());
		}

		const FCapabilityDebugRow* Row(const FCapabilityDebugSnapshot& Snapshot, const UBaseCapability* Capability) const
		{
			return Snapshot.Rows.FindByPredicate([Capability](const FCapabilityDebugRow& Row) { return Row.RegisterOrder == Capability->GetRegisterOrder(); });
		}
	};
}

using namespace CapSelfBlockTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsSelfBlockParentTest, "Capabilities.Core.SelfBlock.ParentFamily", CapTests::Flags)
bool FCapTestsSelfBlockParentTest::RunTest(const FString&)
{
	FDashScene S(false);
	S.Dash->bWant = true;
	S.Walk->bWant = true;
	S.W.Tick();
	TestTrue(TEXT("the dash activates (it ticks before the walk)"), S.Dash->IsActive());
	TestFalse(TEXT("its own parent block holds the sibling"), S.Walk->IsActive());
	TestTrue(TEXT("the sibling is blocked by another capability (the dash)"), S.Walk->IsBlockedByOthers());
	TestFalse(TEXT("the dash is not blocked by its own claim"), S.Dash->IsBlockedByOthers());
	TestFalse(TEXT("IsBlockedNow says the same"), S.Dash->ProbeBlockedNow());
	TestTrue(TEXT("the tag question still sees the claim"), S.Actor->Caps->IsBlocked(Tag(TEXT("CapTest.Move.Dash"))));

	S.Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move")), S.Stun);
	TestTrue(TEXT("a stun on the same tag blocks the dash (cache follows a second claimant)"), S.Dash->IsBlockedByOthers());
	S.Actor->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Move")), S.Stun);
	TestFalse(TEXT("and its release unblocks it while the dash still claims the tag"), S.Dash->IsBlockedByOthers());

	S.Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move.Dash")), S.Stun);
	TestTrue(TEXT("a child-tag block by someone else blocks it too"), S.Dash->IsBlockedByOthers());
	S.Actor->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Move.Dash")), S.Stun);

	S.Dash->bWant = false;
	S.W.Tick();
	TestFalse(TEXT("dash ended"), S.Dash->IsActive());
	TestTrue(TEXT("the sibling runs once the dash released its claim"), S.Walk->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsSelfBlockInactiveClaimTest, "Capabilities.Core.SelfBlock.InactiveOwnClaim", CapTests::Flags)
bool FCapTestsSelfBlockInactiveClaimTest::RunTest(const FString&)
{
	// A claim made in the capability's name while it is inactive does not veto its own activation.
	FDashScene S(false);
	S.Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move")), S.Dash);
	TestTrue(TEXT("could activate under its own claim"), S.Dash->CouldActivate());
	TestFalse(TEXT("the sibling could not"), S.Walk->CouldActivate());
	S.Dash->bWant = true;
	S.W.Tick();
	TestTrue(TEXT("activates"), S.Dash->IsActive());
	S.Actor->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Move")), S.Dash);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsSelfBlockDeactivateTest, "Capabilities.Core.SelfBlock.DeactivateWhenBlocked", CapTests::Flags)
bool FCapTestsSelfBlockDeactivateTest::RunTest(const FString&)
{
	FDashScene S(true);
	S.Dash->bWant = true;
	S.W.Tick(5);
	TestTrue(TEXT("bDeactivateWhenBlocked does not end it on its own claim"), S.Dash->IsActive());
	TestEqual(TEXT("one activation"), S.Dash->Activations, 1);

	S.Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move")), S.Stun);
	S.W.Tick();
	TestFalse(TEXT("a stun on the same parent tag ends it"), S.Dash->IsActive());
	TestTrue(TEXT("as a blocked deactivation"), S.Dash->LastDeactivationBlocked());
	S.W.Tick();
	TestFalse(TEXT("and it stays down while the stun holds"), S.Dash->IsActive());
	S.Actor->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Move")), S.Stun);
	S.W.Tick();
	TestTrue(TEXT("back after the stun"), S.Dash->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsSelfBlockInputTest, "Capabilities.Core.SelfBlock.RoutedInput", CapTests::Flags)
bool FCapTestsSelfBlockInputTest::RunTest(const FString&)
{
	FDashScene S(false);
	S.Dash->bWant = true;
	S.W.Tick();
	const FGameplayTag Jump = Tag(TEXT("CapTest.Input.Jump"));
	S.Actor->Caps->RouteInput(Jump, FInputActionValue(true));
	TestEqual(TEXT("the self-blocking dash gets routed input"), S.Dash->Inputs, 1);
	TestEqual(TEXT("the sibling it blocks does not"), S.Walk->Inputs, 0);

	S.Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move")), S.Stun);
	S.Actor->Caps->RouteInput(Jump, FInputActionValue(true));
	TestEqual(TEXT("a stun withholds it"), S.Dash->Inputs, 1);
	S.Actor->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Move")), S.Stun);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsSelfBlockDebugTest, "Capabilities.Core.SelfBlock.DebugRowsMatchVerdict", CapTests::Flags)
bool FCapTestsSelfBlockDebugTest::RunTest(const FString&)
{
	FDashScene S(false);
	S.Dash->bWant = true;
	S.W.Tick();
	FCapabilityDebugSnapshot Snapshot = CapabilityDebug::Collect(S.W.World);
	const FCapabilityDebugRow* Dash = S.Row(Snapshot, S.Dash);
	const FCapabilityDebugRow* Walk = S.Row(Snapshot, S.Walk);
	if (!TestNotNull(TEXT("dash row"), Dash) || !TestNotNull(TEXT("walk row"), Walk))
	{
		return false;
	}
	TestEqual(TEXT("the dash's own claim is not listed against it"), Dash->Blockers, FString(TEXT("-")));
	TestTrue(TEXT("the sibling's row names the dash"), Walk->Blockers.Contains(S.Dash->GetName()));
	TestFalse(TEXT("and could=no"), Walk->bCouldActivate);

	S.Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move")), S.Stun);
	Snapshot = CapabilityDebug::Collect(S.W.World);
	Dash = S.Row(Snapshot, S.Dash);
	TestTrue(TEXT("a stun is listed on the dash"), Dash && Dash->Blockers.Contains(S.Stun->GetName()));
	TestFalse(TEXT("without the dash itself"), Dash && Dash->Blockers.Contains(S.Dash->GetName()));
	S.Actor->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Move")), S.Stun);

	// Inactive under its own claim: could=yes and no blockers, the verdict the schedule uses.
	S.Dash->bWant = false;
	S.W.Tick();
	S.Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move")), S.Dash);
	Snapshot = CapabilityDebug::Collect(S.W.World);
	Dash = S.Row(Snapshot, S.Dash);
	TestTrue(TEXT("inactive self-claimed row could activate"), Dash && Dash->bCouldActivate == S.Dash->CouldActivate() && Dash->bCouldActivate);
	TestEqual(TEXT("and lists no blocker"), Dash ? Dash->Blockers : FString(), FString(TEXT("-")));
	S.Actor->Caps->UnblockCapabilities(Tag(TEXT("CapTest.Move")), S.Dash);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsSelfBlockMatcherTest, "Capabilities.Core.SelfBlock.Matcher", CapTests::Flags)
bool FCapTestsSelfBlockMatcherTest::RunTest(const FString&)
{
	UCapTestInstigator* Self = NewObject<UCapTestInstigator>(GetTransientPackage());
	UCapTestInstigator* Other = NewObject<UCapTestInstigator>(GetTransientPackage());
	FCapabilityTagClaims Claims;
	TArray<FGameplayTag, TInlineAllocator<8>> Expanded;
	FCapabilityTagClaims::ExpandWithParents(FGameplayTagContainer(Tag(TEXT("CapTest.Move.Dash"))), Expanded);

	Claims.AddBlock(Tag(TEXT("CapTest.Move")), Self);
	TestFalse(TEXT("own parent claim ignored"), Claims.FindMatchingBlocks(Expanded, Self));
	TestTrue(TEXT("without an instigator to ignore it matches"), Claims.FindMatchingBlocks(Expanded, nullptr));
	const uint32 Generation = Claims.Generation();
	Claims.AddBlock(Tag(TEXT("CapTest.Move")), Other);
	TestNotEqual(TEXT("a second claimant changes the generation"), Claims.Generation(), Generation);
	Claims.AddBlock(Tag(TEXT("CapTest.Move.Dash")), Other);
	TArray<FGameplayTag> Matches;
	TestTrue(TEXT("someone else's claims match"), Claims.FindMatchingBlocks(Expanded, Self, &Matches));
	TestEqual(TEXT("both matching tags collected"), Matches.Num(), 2);
	const uint32 Repeated = Claims.Generation();
	Claims.AddBlock(Tag(TEXT("CapTest.Move")), Other);
	TestEqual(TEXT("a repeated claim changes nothing"), Claims.Generation(), Repeated);
	Claims.RemoveBlock(Tag(TEXT("CapTest.Move")), Self);
	Claims.RemoveBlock(Tag(TEXT("CapTest.Move")), Other);
	Claims.RemoveBlock(Tag(TEXT("CapTest.Move.Dash")), Other);
	TestFalse(TEXT("all released"), Claims.HasBlocks());
	return true;
}

#endif
