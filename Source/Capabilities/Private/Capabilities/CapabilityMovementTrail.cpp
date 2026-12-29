// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "Capabilities/CapabilityMovementTrail.h"

#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityNetLog.h"
#include "Capabilities/CapabilityTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"
#include "Net/Core/PropertyConditions/PropertyConditions.h"

namespace CapabilityTrailCVars
{
	bool bEnabled = true;
	FAutoConsoleVariableRef CVarEnabled(TEXT("capabilities.Net.MovementTrail"), bEnabled,
		TEXT("Drive remote proxies from movement crumbs (must match on server and clients at BeginPlay)."));

	float ServerTolerance = 300.0f;
	FAutoConsoleVariableRef CVarServerTolerance(TEXT("capabilities.Net.MovementTrailServerTolerance"), ServerTolerance,
		TEXT("Server replaces relayed sample locations farther than this (cm) from its own simulation of the pawn (0 = off)."));

	constexpr int32 MaxSamplesPerRpc = 16;
	constexpr int32 MaxBufferedSamples = 64;
}

UCapabilityMovementTrail::UCapabilityMovementTrail()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
	SetIsReplicatedByDefault(true);
}

void UCapabilityMovementTrail::BeginPlay()
{
	Super::BeginPlay();
	AActor* Owner = GetOwner();
	const UWorld* World = GetWorld();
	Capabilities = Owner ? Owner->FindComponentByClass<UCapabilityComponent>() : nullptr;
	CharacterMovement = Owner ? Owner->FindComponentByClass<UCharacterMovementComponent>() : nullptr;
	// Decide from the world and the owner, not from the capability component: its BeginPlay may run after ours.
	const bool bNetworked = World && World->GetNetMode() != NM_Standalone && Owner && Owner->GetIsReplicated();
	bTrailActive = CapabilityTrailCVars::bEnabled && Capabilities && bNetworked;
	if (!bTrailActive)
	{
		SetComponentTickEnabled(false);
		return;
	}
	// Do not SetReplicateMovement(false): CharacterMovement then stops sending ServerMove from the owning client and
	// the server loses the pawn. ReplicatedMovement is suppressed per frame through SuppressReplicatedMovement() instead.
}

void UCapabilityMovementTrail::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	StopDriving();
	Super::EndPlay(EndPlayReason);
}

void UCapabilityMovementTrail::StopDriving()
{
	if (bDriving && CharacterMovement)
	{
		CharacterMovement->SetComponentTickEnabled(true);
	}
	bDriving = false;
	Samples.Reset();
}

void UCapabilityMovementTrail::SuppressReplicatedMovement(AActor* Owner)
{
	if (!Owner || !Owner->HasAuthority())
	{
		return;
	}
	const UCapabilityMovementTrail* Trail = Owner->FindComponentByClass<UCapabilityMovementTrail>();
	if (Trail && Trail->IsTrailActive())
	{
		UE::Net::Private::FNetPropertyConditionManager& Conditions = UE::Net::Private::FNetPropertyConditionManager::Get();
		Conditions.SetPropertyActiveOverride(Owner, static_cast<int32>(AActor::ENetFields_Private::ReplicatedMovement), false);
		if (Owner->IsA<ACharacter>())
		{
			// Moving platforms: the based-movement stream would fight the trail on simulated proxies.
			Conditions.SetPropertyActiveOverride(Owner, static_cast<int32>(ACharacter::ENetFields_Private::ReplicatedBasedMovement), false);
		}
	}
}

void UCapabilityMovementTrail::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bTrailActive || !Capabilities)
	{
		return;
	}
	if (!Capabilities->IsNetworked())
	{
		StopDriving(); // torn off: the owner simulates itself again
		return;
	}
	if (Capabilities->HasControl())
	{
		if (bDriving)
		{
			StopDriving(); // control came to this machine
		}
		Record();
	}
	else if (!GetOwner()->HasAuthority())
	{
		Drive();
	}
	else if (CapabilityNetLog::IsEnabled())
	{
		// Server view of a client-controlled pawn (driven by ServerMove), checked against the control trail offline.
		const double WallNow = FPlatformTime::Seconds();
		if (WallNow >= NextServerPoseLogTime)
		{
			NextServerPoseLogTime = WallNow + 0.2;
			CapabilityNetLog::LogPose(Capabilities, TEXT("pose-srv"), Capabilities->GetControlTimeNow(), GetOwner()->GetActorLocation());
		}
	}
}

void UCapabilityMovementTrail::Record()
{
	const uint16 Epoch = Capabilities->GetControlEpoch();
	if (Epoch != SampleEpoch)
	{
		// A new control epoch is a new timeline (possibly after another machine had control): start a fresh history.
		History.Reset();
		SampleEpoch = Epoch;
		NextSendTime = 0.0;
	}
	const double Now = Capabilities->GetControlTimeNow();
	if (Now < NextSendTime)
	{
		return;
	}
	NextSendTime = Now + 1.0 / FMath::Max(1.0f, SendRate);

	const AActor* Owner = GetOwner();
	FCapabilityMovementSample Sample;
	Sample.ControlTime = Now;
	Sample.Location = Owner->GetActorLocation();
	Sample.Rotation = Owner->GetActorRotation();
	Sample.Velocity = Owner->GetVelocity();
	Sample.MovementMode = CharacterMovement ? static_cast<uint8>(CharacterMovement->MovementMode) : 0;
	if (History.IsEmpty() || FVector::DistSquared(FVector(History.Last().Location), FVector(Sample.Location)) > FMath::Square(TeleportDistance))
	{
		Sample.Flags |= FCapabilityMovementSample::Teleport;
	}
	History.Add(Sample);
	CapabilityNetLog::LogPose(Capabilities, TEXT("pose-ctl"), Now, Sample.Location, Epoch);
	while (History.Num() > FMath::Clamp(Redundancy, 1, CapabilityTrailCVars::MaxSamplesPerRpc))
	{
		History.RemoveAt(0, 1, EAllowShrinking::No);
	}
	if (Owner->HasAuthority())
	{
		MulticastSamples(Epoch, History);
	}
	else
	{
		ServerSamples(Epoch, History);
	}
}

uint8 UCapabilityMovementTrail::SanitizeClientMode(uint8 Mode, uint8 ServerMode, bool bAllowCustom)
{
	if (Mode >= static_cast<uint8>(MOVE_MAX) || (Mode == static_cast<uint8>(MOVE_Custom) && !bAllowCustom))
	{
		return ServerMode;
	}
	return Mode;
}

void UCapabilityMovementTrail::ServerSamples_Implementation(uint16 Epoch, const TArray<FCapabilityMovementSample>& InSamples)
{
	// The server simulates client-controlled pawns with CharacterMovement; it only checks and relays the trail.
	if (!Capabilities || Capabilities->HasControl() || Epoch != Capabilities->GetControlEpoch() || !Capabilities->IsOwnerConnectionControl() ||
		InSamples.IsEmpty() || InSamples.Num() > CapabilityTrailCVars::MaxSamplesPerRpc)
	{
		return;
	}
	// Every accepted call goes to every client: a control side sending each frame at 300 fps would multiply traffic.
	const double Now = FPlatformTime::Seconds();
	if (Now - LastServerSamplesTime < 0.5 / FMath::Max(SendRate, 1.0f))
	{
		return;
	}
	LastServerSamplesTime = Now;
	TArray<FCapabilityMovementSample> Checked = InSamples;
	const FVector ServerLocation = GetOwner()->GetActorLocation();
	const uint8 ServerMode = CharacterMovement ? static_cast<uint8>(CharacterMovement->MovementMode) : static_cast<uint8>(MOVE_Walking);
	for (FCapabilityMovementSample& Sample : Checked)
	{
		if (!FMath::IsFinite(Sample.ControlTime) || Sample.Location.ContainsNaN() || Sample.Velocity.ContainsNaN() ||
			Sample.Rotation.ContainsNaN())
		{
			return;
		}
		// Same clock rules as crumbs (a time far ahead would switch the observers' jitter buffer off for the epoch).
		Capabilities->NormalizeClientSampleTime(Sample.ControlTime);
		Sample.MovementMode = SanitizeClientMode(Sample.MovementMode, ServerMode, bAllowCustomMovementMode); // observers SetMovementMode to it
		if (CapabilityTrailCVars::ServerTolerance > 0.0f &&
			FVector::DistSquared(FVector(Sample.Location), ServerLocation) > FMath::Square(CapabilityTrailCVars::ServerTolerance))
		{
			// Other clients see what the server simulates, not a pose the server never accepted.
			Sample.Location = ServerLocation;
			Sample.Velocity = GetOwner()->GetVelocity();
			Sample.Flags |= FCapabilityMovementSample::Teleport;
		}
	}
	MulticastSamples(Epoch, Checked);
}

void UCapabilityMovementTrail::MulticastSamples_Implementation(uint16 Epoch, const TArray<FCapabilityMovementSample>& InSamples)
{
	if (!GetOwner() || GetOwner()->HasAuthority() || !Capabilities || !Capabilities->IsNetworked() || Capabilities->HasControl())
	{
		return;
	}
	Receive(Epoch, InSamples);
}

void UCapabilityMovementTrail::Receive(uint16 Epoch, const TArray<FCapabilityMovementSample>& InSamples)
{
	if (InSamples.IsEmpty() || InSamples.Num() > CapabilityTrailCVars::MaxSamplesPerRpc)
	{
		return;
	}
	if (Epoch != SampleEpoch)
	{
		if (SampleEpoch != 0 && !IsNewerCapabilityEpoch(Epoch, SampleEpoch))
		{
			return; // a late packet of a previous control side
		}
		// Another control side (possibly another machine and clock): its timeline starts here.
		Samples.Reset();
		SampleEpoch = Epoch;
	}
	const double Last = Samples.Num() > 0 ? Samples.Last().ControlTime : -1.0;
	for (const FCapabilityMovementSample& Sample : InSamples)
	{
		if (Sample.ControlTime > Last && FMath::IsFinite(Sample.ControlTime))
		{
			Samples.Add(Sample);
		}
	}
	if (Samples.Num() > CapabilityTrailCVars::MaxBufferedSamples)
	{
		Samples.RemoveAt(0, Samples.Num() - CapabilityTrailCVars::MaxBufferedSamples, EAllowShrinking::No);
	}
	Capabilities->NoteControlTimeSample(Epoch, InSamples.Last().ControlTime);
}

void UCapabilityMovementTrail::Drive()
{
	double Time = 0.0;
	if (Samples.IsEmpty() || !Capabilities->GetPlaybackControlTime(SampleEpoch, Time))
	{
		return;
	}
	if (!bDriving && CharacterMovement)
	{
		CharacterMovement->SetComponentTickEnabled(false);
	}
	bDriving = true;

	// Drop samples fully behind the playback cursor (keep one before it for interpolation).
	int32 FirstNeeded = 0;
	while (FirstNeeded + 1 < Samples.Num() && Samples[FirstNeeded + 1].ControlTime <= Time)
	{
		++FirstNeeded;
	}
	if (FirstNeeded > 0)
	{
		Samples.RemoveAt(0, FirstNeeded, EAllowShrinking::No);
	}

	const FCapabilityMovementSample& A = Samples[0];
	FVector Location = A.Location;
	FRotator Rotation = A.Rotation;
	FVector Velocity = A.Velocity;
	uint8 Mode = A.MovementMode;
	bool bTeleport = (A.Flags & FCapabilityMovementSample::Teleport) != 0 && FirstNeeded > 0;
	if (Samples.Num() > 1 && Time > A.ControlTime)
	{
		const FCapabilityMovementSample& B = Samples[1];
		if ((B.Flags & FCapabilityMovementSample::Teleport) == 0)
		{
			const double Span = FMath::Max(B.ControlTime - A.ControlTime, 1e-4);
			const float Alpha = static_cast<float>(FMath::Clamp((Time - A.ControlTime) / Span, 0.0, 1.0));
			Location = FMath::Lerp(FVector(A.Location), FVector(B.Location), Alpha);
			Rotation = FQuat::Slerp(A.Rotation.Quaternion(), B.Rotation.Quaternion(), Alpha).Rotator();
			Velocity = FMath::Lerp(FVector(A.Velocity), FVector(B.Velocity), Alpha);
			Mode = Alpha < 0.5f ? A.MovementMode : B.MovementMode;
		}
		// else: hold A until the teleport sample becomes current, then snap to it
	}
	else if (Time > A.ControlTime)
	{
		Location += Velocity * static_cast<float>(FMath::Min(Time - A.ControlTime, static_cast<double>(MaxExtrapolation)));
	}

	GetOwner()->SetActorLocationAndRotation(Location, Rotation, false, nullptr, bTeleport ? ETeleportType::TeleportPhysics : ETeleportType::None);
	const double WallNow = FPlatformTime::Seconds();
	if (WallNow >= NextPoseLogTime)
	{
		NextPoseLogTime = WallNow + 0.1;
		CapabilityNetLog::LogPose(Capabilities, TEXT("pose-rem"), Time, Location, SampleEpoch);
	}
	if (CharacterMovement)
	{
		if (static_cast<uint8>(CharacterMovement->MovementMode) != Mode)
		{
			CharacterMovement->SetMovementMode(static_cast<EMovementMode>(Mode));
		}
		// After the mode: entering Walking clears vertical velocity.
		CharacterMovement->Velocity = Velocity;
	}
}
