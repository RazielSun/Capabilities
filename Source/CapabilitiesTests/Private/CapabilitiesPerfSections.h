// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// Benchmarks: where the measured frames went, by schedule section (FCapabilityScheduleStats::LastSectionMs).

#include "Capabilities/CapabilitySystem.h"
#include "Containers/UnrealString.h"

namespace CapTests
{
	struct FSectionSum
	{
		double Ms[FCapabilityScheduleStats::NumSections] = {};
		int32 Frames = 0;

		/** After a measured W.Tick(). */
		void Add(const UCapabilitySystem* System)
		{
			if (!System)
			{
				return;
			}
			for (int32 Section = 0; Section < FCapabilityScheduleStats::NumSections; ++Section)
			{
				Ms[Section] += System->GetStats().LastSectionMs[Section];
			}
			++Frames;
		}

		/** "PHASES <label>: Mutations=0.001 ClaimPrune=0.120 ..." in ms per frame (sections under 0.0005 ms left out). */
		FString Line(const TCHAR* Label) const
		{
			FString Out = FString::Printf(TEXT("PHASES %s:"), Label);
			for (int32 Section = 0; Section < FCapabilityScheduleStats::NumSections; ++Section)
			{
				const double PerFrame = Ms[Section] / FMath::Max(1, Frames);
				if (PerFrame >= 0.0005)
				{
					Out += FString::Printf(TEXT(" %s=%.3f"), GetScheduleSectionName(static_cast<ECapabilityScheduleSection>(Section)), PerFrame);
				}
			}
			return Out;
		}
	};
}
