// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityNetLog.h"

#include "Capabilities/BaseCapability.h"
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityTestHooks.h"
#include "Capabilities/CapabilityTypes.h"
#include "Engine/NetDriver.h"
#include "Engine/PackageMapClient.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"

namespace CapabilityNetLog
{
#if CAPABILITIES_TEST_HOOKS
	namespace
	{
		FString CVarLogFile;
		FAutoConsoleVariableRef CVarLogFileRef(TEXT("capabilities.Net.LogFile"), CVarLogFile,
			TEXT("Write the crumb trace to this file (same as -CapNetLog=<path>). Test builds only."), ECVF_Cheat);

		FArchive* Writer = nullptr;
		FString OpenedPath;
		FString ProcessTag;
		FString CommandLinePath;
		bool bCommandLineParsed = false;

		const FString& ResolvePath()
		{
			if (!bCommandLineParsed)
			{
				bCommandLineParsed = true;
				if (CapabilityTestHooks::AreEnabled())
				{
					FParse::Value(FCommandLine::Get(), TEXT("CapNetLog="), CommandLinePath);
				}
				if (!FParse::Value(FCommandLine::Get(), TEXT("CapNetTag="), ProcessTag))
				{
					ProcessTag = FString::Printf(TEXT("pid%u"), FPlatformProcess::GetCurrentProcessId());
				}
			}
			return CommandLinePath.IsEmpty() ? CVarLogFile : CommandLinePath;
		}

		FArchive* GetWriter()
		{
			const FString& Path = ResolvePath();
			if (Path.IsEmpty())
			{
				return nullptr;
			}
			if (Writer && Path == OpenedPath)
			{
				return Writer;
			}
			delete Writer;
			Writer = IFileManager::Get().CreateFileWriter(*Path, FILEWRITE_AllowRead);
			OpenedPath = Path;
			return Writer;
		}

		void WriteLine(const FString& Line)
		{
			if (FArchive* Out = GetWriter())
			{
				FTCHARToUTF8 Utf8(*(Line + TEXT("\n")));
				Out->Serialize(const_cast<ANSICHAR*>(Utf8.Get()), Utf8.Length());
				// No per-line Flush: on Windows it is FlushFileBuffers (a disk sync) costing milliseconds.
			}
		}

		const TCHAR* RoleOf(const UWorld* World)
		{
			if (!World)
			{
				return TEXT("?");
			}
			switch (World->GetNetMode())
			{
			case NM_DedicatedServer: return TEXT("dserver");
			case NM_ListenServer: return TEXT("lserver");
			case NM_Client: return TEXT("client");
			default: return TEXT("standalone");
			}
		}

		const TCHAR* KindOf(ECapabilityCrumbKind Kind)
		{
			switch (Kind)
			{
			case ECapabilityCrumbKind::Activate: return TEXT("A");
			case ECapabilityCrumbKind::Deactivate: return TEXT("D");
			case ECapabilityCrumbKind::Event: return TEXT("E");
			case ECapabilityCrumbKind::Block: return TEXT("B");
			default: return TEXT("U");
			}
		}

		FString Prefix(const UCapabilityComponent* Component, const TCHAR* Event, int32 EpochOverride = -1)
		{
			const UWorld* World = Component ? Component->GetWorld() : nullptr;
			const AActor* Owner = Component ? Component->GetOwner() : nullptr;
			return FString::Printf(TEXT("wall=%.6f t=%.4f proc=%s role=%s ev=%s actor=%s cls=%s ctl=%d epoch=%u lrole=%d"),
				FPlatformTime::Seconds(), World ? World->GetTimeSeconds() : 0.0, *ProcessTag, RoleOf(World), Event,
				*GetActorKey(Owner), Owner ? *Owner->GetClass()->GetName() : TEXT("-"),
				Component && Component->HasControl() ? 1 : 0, EpochOverride >= 0 ? static_cast<uint32>(EpochOverride) : (Component ? Component->GetLogEpoch() : 0u),
				Owner ? static_cast<int32>(Owner->GetLocalRole()) : -1);
		}
	}

	bool IsEnabled()
	{
		return !ResolvePath().IsEmpty();
	}

	void Shutdown()
	{
		if (Writer)
		{
			Writer->Flush();
			delete Writer;
			Writer = nullptr;
		}
		OpenedPath.Reset();
	}

	FString GetActorKey(const AActor* Actor)
	{
		if (!Actor)
		{
			return TEXT("-");
		}
		if (const UWorld* World = Actor->GetWorld())
		{
			if (const UNetDriver* Driver = World->GetNetDriver())
			{
				if (Driver->GuidCache.IsValid())
				{
					// The server assigns the guid on first use so its log keys match the clients'.
					const FNetworkGUID Guid = Driver->IsServer() ? Driver->GuidCache->GetOrAssignNetGUID(const_cast<AActor*>(Actor)) : Driver->GuidCache->GetNetGUID(Actor);
					if (Guid.IsValid())
					{
						return Guid.ToString();
					}
				}
			}
		}
		return Actor->GetName();
	}

	void LogCrumb(const UCapabilityComponent* Component, const TCHAR* Event, const FCapabilityCrumb& Crumb, const UBaseCapability* Capability, int32 EpochOverride)
	{
		if (!IsEnabled())
		{
			return;
		}
		WriteLine(FString::Printf(TEXT("%s seq=%u kind=%s cap=%s name=%s tag=%s ctime=%.4f q=%d"), *Prefix(Component, Event, EpochOverride), Crumb.Seq,
			KindOf(Crumb.Kind), Capability ? *Capability->GetClass()->GetName() : (Crumb.CapabilityId ? TEXT("?") : TEXT("-")),
			Crumb.Name.IsNone() ? TEXT("-") : *Crumb.Name.ToString(), Crumb.Tag.IsValid() ? *Crumb.Tag.ToString() : TEXT("-"),
			Crumb.ControlTime, Component ? Component->GetIncomingQueueNum() : 0));
	}

	void LogEpoch(const UCapabilityComponent* Component)
	{
		if (IsEnabled())
		{
			WriteLine(Prefix(Component, TEXT("epoch")));
		}
	}

	void LogNote(const UCapabilityComponent* Component, const FString& Note)
	{
		if (IsEnabled())
		{
			WriteLine(FString::Printf(TEXT("%s note=\"%s\""), *Prefix(Component, TEXT("note")), *Note));
		}
	}

	void LogPose(const UCapabilityComponent* Component, const TCHAR* Event, double ControlTime, const FVector& Location, int32 EpochOverride)
	{
		if (IsEnabled())
		{
			WriteLine(FString::Printf(TEXT("%s ctime=%.4f x=%.1f y=%.1f z=%.1f"), *Prefix(Component, Event, EpochOverride), ControlTime, Location.X, Location.Y, Location.Z));
		}
	}

	void LogWorldLine(const UWorld* World, const FString& Line)
	{
		if (IsEnabled())
		{
			GetWriter();
			WriteLine(FString::Printf(TEXT("wall=%.6f t=%.4f proc=%s role=%s %s"), FPlatformTime::Seconds(),
				World ? World->GetTimeSeconds() : 0.0, *ProcessTag, RoleOf(World), *Line));
			Flush();
		}
	}

	void Flush()
	{
		if (Writer)
		{
			Writer->Flush();
		}
	}
#else
	bool IsEnabled() { return false; }
	void Shutdown() {}
	FString GetActorKey(const AActor* Actor) { return Actor ? Actor->GetName() : FString(TEXT("-")); }
	void LogCrumb(const UCapabilityComponent*, const TCHAR*, const FCapabilityCrumb&, const UBaseCapability*, int32) {}
	void LogEpoch(const UCapabilityComponent*) {}
	void LogNote(const UCapabilityComponent*, const FString&) {}
	void LogPose(const UCapabilityComponent*, const TCHAR*, double, const FVector&, int32) {}
	void LogWorldLine(const UWorld*, const FString&) {}
	void Flush() {}
#endif
}
