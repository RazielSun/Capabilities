// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// Blocker and active-tag claims through UCapabilityComponent: direction, idempotence, hierarchy, published edges and
// the cleanup of stale or forgotten claims.

#include "CapabilitiesTestWorld.h"

#include "Capabilities/CapabilityTagClaims.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace CapTests;

namespace CapTagTests
{
	/** Records every published active-tag edge in order. */
	struct FEdgeLog
	{
		TArray<TPair<FGameplayTag, bool>> Edges;
		void Bind(UCapabilityComponent& Component)
		{
			Component.OnActiveTagChanged.AddLambda([this](FGameplayTag Changed, bool bActive) { Edges.Emplace(Changed, bActive); });
		}
	};

	UCapTestInstigator* MakeInstigator() { return NewObject<UCapTestInstigator>(GetTransientPackage()); }
}

using namespace CapTagTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsEdgesDuplicateTest, "Capabilities.Core.ActiveTagEdges.DuplicateClaimsOneEdge", CapTests::Flags)
bool FCapTestsEdgesDuplicateTest::RunTest(const FString&)
{
	FEdgeLog Log; // outlives the world: EndPlay may still publish edges
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	Log.Bind(*Actor->Caps);
	UObject* First = MakeInstigator();
	UObject* Second = MakeInstigator();
	const FGameplayTag Busy = Tag(TEXT("CapTest.State.Busy"));

	Actor->Caps->AddActiveTag(Busy, First);
	Actor->Caps->AddActiveTag(Busy, First);
	Actor->Caps->AddActiveTag(Busy, Second);
	if (!TestEqual(TEXT("one rising edge for three claims"), Log.Edges.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("rising"), Log.Edges[0].Value);

	Actor->Caps->RemoveActiveTag(Busy, First);
	TestEqual(TEXT("another claim holds the tag"), Log.Edges.Num(), 1);
	Actor->Caps->RemoveActiveTag(Busy, First);
	TestEqual(TEXT("a repeated release is a no-op"), Log.Edges.Num(), 1);
	Actor->Caps->RemoveActiveTag(Busy, Second);
	if (TestEqual(TEXT("the last release falls"), Log.Edges.Num(), 2))
	{
		TestFalse(TEXT("falling"), Log.Edges[1].Value);
		TestTrue(TEXT("on the tag"), Log.Edges[1].Key == Busy);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsEdgesInvalidTest, "Capabilities.Core.ActiveTagEdges.InvalidClaimPublishesNothing", CapTests::Flags)
bool FCapTestsEdgesInvalidTest::RunTest(const FString&)
{
	FEdgeLog Log; // outlives the world: EndPlay may still publish edges
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	Log.Bind(*Actor->Caps);
	AddExpectedMessage(TEXT("Ignoring invalid active tag claim"), EAutomationExpectedErrorFlags::Contains, 1);
	Actor->Caps->AddActiveTag(Tag(TEXT("CapTest.State.Busy")), nullptr);
	Actor->Caps->RemoveActiveTag(Tag(TEXT("CapTest.State.Busy")), nullptr);
	TestEqual(TEXT("no edge for a claim without an instigator"), Log.Edges.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsEdgesStalePruneTest, "Capabilities.Core.ActiveTagEdges.StalePruneClearsOnce", CapTests::Flags)
bool FCapTestsEdgesStalePruneTest::RunTest(const FString&)
{
	FEdgeLog Log; // outlives the world: EndPlay may still publish edges
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	Log.Bind(*Actor->Caps);
	UObject* Instigator = MakeInstigator();
	Actor->Caps->AddActiveTag(Tag(TEXT("CapTest.State.Busy")), Instigator);
	Instigator->MarkAsGarbage();
	AddExpectedMessage(TEXT("Pruned stale active tag claim"), EAutomationExpectedErrorFlags::Contains, 1);
	W.System()->TickCapabilities(0.1f);
	W.System()->TickCapabilities(0.1f);
	if (TestEqual(TEXT("rise, then one fall over two frames"), Log.Edges.Num(), 2))
	{
		TestFalse(TEXT("falling"), Log.Edges[1].Value);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsTagsDirectionalTest, "Capabilities.Core.Tags.ClaimsDirectionalAndIdempotent", CapTests::Flags)
bool FCapTestsTagsDirectionalTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	UCapabilityComponent* Caps = Actor->Caps;
	UObject* First = MakeInstigator();
	UObject* Second = MakeInstigator();
	const FGameplayTag Move = Tag(TEXT("CapTest.Move"));
	const FGameplayTag Dash = Tag(TEXT("CapTest.Move.Dash"));
	const FGameplayTag Dashing = Tag(TEXT("CapTest.State.Move.Dashing"));

	Caps->BlockCapabilities(Move, First);
	Caps->BlockCapabilities(Move, First);
	TestTrue(TEXT("a parent blocker blocks the child"), Caps->IsBlocked(Dash));
	Caps->BlockCapabilities(Move, Second);
	Caps->UnblockCapabilities(Move, First);
	TestTrue(TEXT("the second instigator still blocks (a repeated claim is one claim)"), Caps->IsBlocked(Dash));
	Caps->UnblockCapabilities(Move, Second);
	TestFalse(TEXT("released"), Caps->IsBlocked(Dash));
	Caps->AddActiveTag(Dashing, First);
	TestTrue(TEXT("active tag published"), Caps->HasActiveTag(Dashing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsTagsChildBlockerTest, "Capabilities.Core.Tags.ChildBlockerNotParent", CapTests::Flags)
bool FCapTestsTagsChildBlockerTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move.Dash")), MakeInstigator());
	TestFalse(TEXT("a child blocker does not block the parent"), Actor->Caps->IsBlocked(Tag(TEXT("CapTest.Move"))));
	TestFalse(TEXT("nor an unrelated tag"), Actor->Caps->IsBlocked(Tag(TEXT("CapTest.State.Move.Dashing"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsTagsDescendantQueryTest, "Capabilities.Core.Tags.DescendantSatisfiesParentQuery", CapTests::Flags)
bool FCapTestsTagsDescendantQueryTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	UObject* Instigator = MakeInstigator();
	const FGameplayTag Parent = Tag(TEXT("CapTest.State.Move"));
	const FGameplayTag Child = Tag(TEXT("CapTest.State.Move.Dashing"));

	Actor->Caps->AddActiveTag(Child, Instigator);
	TestTrue(TEXT("a published child satisfies a parent query"), Actor->Caps->HasActiveTag(Parent));
	Actor->Caps->RemoveActiveTag(Child, Instigator);
	Actor->Caps->AddActiveTag(Parent, Instigator);
	TestFalse(TEXT("a published parent does not satisfy a child query"), Actor->Caps->HasActiveTag(Child));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsTagsStaleBlockerTest, "Capabilities.Core.Tags.Cleanup.StaleBlockerPrunedAtFrame", CapTests::Flags)
bool FCapTestsTagsStaleBlockerTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	Add<UCapProbeA>(Actor);
	FTestWorld::Finish(Actor);
	UObject* Instigator = MakeInstigator();
	Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move")), Instigator);
	TestTrue(TEXT("blocked"), Actor->Caps->IsBlocked(Tag(TEXT("CapTest.Move.Dash"))));
	Instigator->MarkAsGarbage();
	AddExpectedMessage(TEXT("Pruned stale blocker claim"), EAutomationExpectedErrorFlags::Contains, 1);
	W.System()->TickCapabilities(0.1f);
	TestFalse(TEXT("a dead instigator's blocker is gone at the frame boundary"), Actor->Caps->IsBlocked(Tag(TEXT("CapTest.Move.Dash"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsTagsZeroCapsPruneTest, "Capabilities.Core.Tags.Cleanup.ZeroCapabilitiesStillPrune", CapTests::Flags)
bool FCapTestsTagsZeroCapsPruneTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	FTestWorld::Finish(Actor);
	UObject* Instigator = MakeInstigator();
	Actor->Caps->BlockCapabilities(Tag(TEXT("CapTest.Move")), Instigator);
	Instigator->MarkAsGarbage();
	AddExpectedMessage(TEXT("Pruned stale blocker claim"), EAutomationExpectedErrorFlags::Contains, 1);
	W.System()->TickCapabilities(0.1f);
	TestFalse(TEXT("a component without capabilities prunes too"), Actor->Caps->IsBlocked(Tag(TEXT("CapTest.Move"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsTagsRemovalClearsTest, "Capabilities.Core.Tags.Cleanup.RemovalClearsForgottenClaims", CapTests::Flags)
bool FCapTestsTagsRemovalClearsTest::RunTest(const FString&)
{
	FTestWorld W;
	ACapTestActor* Actor = W.Begin();
	UCapProbeA* Blocker = Add<UCapProbeA>(Actor);
	Blocker->BlockTagWhenActive = Tag(TEXT("CapTest.Move"));
	Blocker->bLeakBlock = true;
	Blocker->bWant = true;
	Blocker->bOneShot = true;
	FTestWorld::Finish(Actor);
	W.System()->TickCapabilities(0.1f);
	TestTrue(TEXT("the claim outlives the deactivation"), Actor->Caps->IsBlocked(Tag(TEXT("CapTest.Move"))));
	AddExpectedMessage(TEXT("left residual blocker claim"), EAutomationExpectedErrorFlags::Contains, 1);
	Actor->Caps->RemoveCapability(Blocker);
	TestFalse(TEXT("removal clears what the hooks forgot"), Actor->Caps->IsBlocked(Tag(TEXT("CapTest.Move"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsTagsPruneClaimantsTest, "Capabilities.Core.Tags.Cleanup.PruneChecksEveryClaimant", CapTests::Flags)
bool FCapTestsTagsPruneClaimantsTest::RunTest(const FString&)
{
	// The claims prune by distinct instigator (0.6.4): every claim of a dead one goes, a living one's claims stay, and a
	// claim released or re-made in between keeps the bookkeeping exact.
	FCapabilityTagClaims Claims;
	UObject* Alive = MakeInstigator();
	UObject* Dead = MakeInstigator();
	Alive->AddToRoot();
	Claims.AddBlock(Tag(TEXT("CapTest.Move")), Alive);
	Claims.AddBlock(Tag(TEXT("CapTest.Move")), Dead);
	Claims.AddBlock(Tag(TEXT("CapTest.Action")), Dead);
	Claims.AddActive(Tag(TEXT("CapTest.State.Busy")), Dead);
	Claims.AddActive(Tag(TEXT("CapTest.State.Busy")), Alive);
	Claims.RemoveBlock(Tag(TEXT("CapTest.Action")), Dead);
	Claims.AddBlock(Tag(TEXT("CapTest.Action")), Dead);
	TestEqual(TEXT("nothing stale yet"), Claims.PruneStale(TEXT("Test"), [](FGameplayTag) {}), 0);
	Dead->MarkAsGarbage();
	AddExpectedMessage(TEXT("Pruned stale"), EAutomationExpectedErrorFlags::Contains, 3);
	TArray<FGameplayTag> Cleared;
	TestEqual(TEXT("three claims of the dead instigator"), Claims.PruneStale(TEXT("Test"), [&Cleared](FGameplayTag T) { Cleared.Add(T); }), 3);
	TestTrue(TEXT("the living blocker stays"), Claims.IsTagBlocked(Tag(TEXT("CapTest.Move"))));
	TestFalse(TEXT("the dead one's own tag is free"), Claims.IsTagBlocked(Tag(TEXT("CapTest.Action"))));
	TestTrue(TEXT("still published by the living one"), Claims.HasActiveTag(Tag(TEXT("CapTest.State.Busy"))) && Cleared.IsEmpty());
	TestEqual(TEXT("a second prune finds nothing"), Claims.PruneStale(TEXT("Test"), [](FGameplayTag) {}), 0);
	AddExpectedMessage(TEXT("left residual"), EAutomationExpectedErrorFlags::Contains, 2);
	Claims.RemoveAllBy(Alive, TEXT("Test"), [&Cleared](FGameplayTag T) { Cleared.Add(T); });
	TestTrue(TEXT("empty after the last instigator left"), Claims.IsEmpty() && Cleared.Num() == 1);
	Alive->RemoveFromRoot();
	return true;
}

#endif
