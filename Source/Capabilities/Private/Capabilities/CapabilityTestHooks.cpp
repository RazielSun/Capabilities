// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityTestHooks.h"

#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/Parse.h"

namespace CapabilityTestHooks
{
#if CAPABILITIES_TEST_HOOKS
	namespace
	{
		struct FHooks
		{
			double ClockSkew = 0.0;
			double QuiesceUtc = 0.0;
			double QuitAfter = 0.0;
			double QuitUtc = 0.0;
			FString TravelUrl;

			FHooks()
			{
				const TCHAR* CommandLine = FCommandLine::Get();
				if (!AreEnabled())
				{
					return;
				}
				FParse::Value(CommandLine, TEXT("CapClockSkew="), ClockSkew);
				FParse::Value(CommandLine, TEXT("CapQuiesceUtc="), QuiesceUtc);
				FParse::Value(CommandLine, TEXT("CapQuitAfter="), QuitAfter);
				FParse::Value(CommandLine, TEXT("CapQuitUtc="), QuitUtc);
				FParse::Value(CommandLine, TEXT("CapTravel="), TravelUrl);
			}
		};

		const FHooks& Get()
		{
			static const FHooks Hooks;
			return Hooks;
		}

		double UtcNow()
		{
			return static_cast<double>((FDateTime::UtcNow() - FDateTime(1970, 1, 1)).GetTotalSeconds());
		}
	}

	bool AreEnabled()
	{
		static const bool bEnabled = FParse::Param(FCommandLine::Get(), TEXT("CapTestHooks"));
		return bEnabled;
	}
	double GetClockSkew() { return Get().ClockSkew; }
	bool IsQuiescing() { return Get().QuiesceUtc > 0.0 && UtcNow() >= Get().QuiesceUtc; }
	bool IsStateDumpDue() { return Get().QuiesceUtc > 0.0 && UtcNow() >= Get().QuiesceUtc + 4.0; }
	double GetQuitAfter() { return Get().QuitAfter; }
	bool IsQuitUtcDue() { return Get().QuitUtc > 0.0 && UtcNow() >= Get().QuitUtc; }
	const FString& GetTravelUrl() { return Get().TravelUrl; }
#else
	bool AreEnabled() { return false; }
	double GetClockSkew() { return 0.0; }
	bool IsQuiescing() { return false; }
	bool IsStateDumpDue() { return false; }
	double GetQuitAfter() { return 0.0; }
	bool IsQuitUtcDue() { return false; }
	const FString& GetTravelUrl()
	{
		static const FString Empty;
		return Empty;
	}
#endif
}
