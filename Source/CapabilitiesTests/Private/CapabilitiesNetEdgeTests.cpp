// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

// Regressions for the network half's edges that plain data can show.

#include "CapabilitiesTestWorld.h"

#include "Capabilities/CapabilityServerRelay.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace CapNetEdgeTests
{
	/** A composition with one crumb capability (id 7) that the server's own block forbids. */
	struct FOneCapabilityState : public ICapabilityServerState
	{
		virtual FCapability Describe(uint32 Id) const override
		{
			FCapability Capability;
			Capability.bFound = Capability.bCrumb = Id == 7;
			return Capability;
		}
		virtual int32 NumCrumbCapabilities() const override { return 1; }
		virtual bool IsBlockedByServer(uint32 Id) const override { return Id == 7; }
		virtual bool HasNetBlock(const FCapabilityNetBlock&) const override { return false; }
		virtual int32 NumNetBlocks() const override { return 0; }
		virtual bool IsServerKey(FName) const override { return false; }
		virtual bool IsServerBlockDesired(const FCapabilityNetBlock&) const override { return false; }
		virtual bool ValidateCrumb(const FCapabilityCrumb&) const override { return true; }
	};

	FCapabilityCrumb Activation(uint32 Seq, uint32 CapabilityId)
	{
		FCapabilityCrumb Crumb;
		Crumb.Seq = Seq;
		Crumb.Kind = ECapabilityCrumbKind::Activate;
		Crumb.CapabilityId = CapabilityId;
		return Crumb;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCapTestsForgedIdsBoundedTest, "Capabilities.Core.ServerRelay.ForgedIdsAreNotRemembered", CapTests::Flags)
bool FCapTestsForgedIdsBoundedTest::RunTest(const FString&)
{
	using namespace CapNetEdgeTests;
	const FOneCapabilityState State;
	FCapabilityServerLimits Limits;
	Limits.Trust = ECapabilityNetTrust::Validated;
	Limits.MaxCrumbsPerSecond = 1 << 20;
	FCapabilityServerRelay Relay;
	for (uint32 Id = 100; Id < 4196; ++Id)
	{
		const FCapabilityCrumb Crumb = Activation(Id, Id);
		Relay.NoteDecision(Crumb, Relay.Validate(Crumb, State, 0.0, Limits));
	}
	TestEqual(TEXT("unknown capability ids never enter the rejected set"), Relay.NumRejectedActivations(), 0);

	const FCapabilityCrumb Known = Activation(5000, 7);
	const FCapabilityCrumbDecision Decision = Relay.Validate(Known, State, 0.0, Limits);
	TestTrue(TEXT("the known capability's activation is refused by the server block"), Decision.Verdict == ECapabilityCrumbVerdict::Reject);
	Relay.NoteDecision(Known, Decision);
	TestEqual(TEXT("and remembered"), Relay.NumRejectedActivations(), 1);
	return true;
}

#endif
