// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "CapabilityShowDebug.h"

#include "Capabilities/CapabilityDebug.h"

#if CAPABILITIES_WITH_SHOWDEBUG

#include "DisplayDebugHelpers.h"
#include "Engine/Canvas.h"
#include "GameFramework/HUD.h"
#include "Math/ColorList.h"
#include "Misc/CoreMisc.h"

namespace CapabilityShowDebug
{
	const FName DisplayName(TEXT("Capabilities"));

	FDelegateHandle Handle;

	void Draw(AHUD* HUD, UCanvas* Canvas, const FDebugDisplayInfo& DisplayInfo, float& YL, float& YPos)
	{
		if (!DisplayInfo.IsDisplayOn(DisplayName) || !HUD || !Canvas)
		{
			return;
		}
		AActor* Picked = HUD->GetCurrentDebugTargetActor();
		const AActor* Target = CapabilityDebug::FindDebugTarget(Picked);
		FDisplayDebugManager& Out = Canvas->DisplayDebugManager;
		if (!Target)
		{
			Out.SetDrawColor(GColorList.GetFColorByName(CapabilityDebug::GetLineColorName(ECapabilityDebugLineKind::Header)));
			Out.DrawString(FString::Printf(TEXT("Capabilities: %s has no capability component"), *GetNameSafe(Picked)));
			return;
		}
		for (const FCapabilityDebugTextLine& Line : CapabilityDebug::MakeTextLines(CapabilityDebug::CollectActor(Target)))
		{
			Out.SetDrawColor(GColorList.GetFColorByName(CapabilityDebug::GetLineColorName(Line.Kind)));
			Out.DrawString(Line.Text);
		}
	}

	void Register()
	{
		if (!Handle.IsValid() && !IsRunningDedicatedServer())
		{
			Handle = AHUD::OnShowDebugInfo.AddStatic(&Draw);
		}
	}

	void Unregister()
	{
		if (Handle.IsValid())
		{
			AHUD::OnShowDebugInfo.Remove(Handle);
			Handle.Reset();
		}
	}
}

#endif

bool CapabilityDebug::IsShowDebugRegistered()
{
#if CAPABILITIES_WITH_SHOWDEBUG
	return CapabilityShowDebug::Handle.IsValid();
#else
	return false;
#endif
}
