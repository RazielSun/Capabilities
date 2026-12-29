// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/NetSerialization.h"

#include "CapabilityMovementTrail.generated.h"

class UCapabilityComponent;
class UCharacterMovementComponent;

USTRUCT()
struct CAPABILITIES_API FCapabilityMovementSample
{
	GENERATED_BODY()

	enum EFlags : uint8
	{
		/** The pose jumped (respawn, teleport): remote sides snap to it instead of interpolating across. */
		Teleport = 1 << 0,
	};

	UPROPERTY()
	double ControlTime = 0.0;

	UPROPERTY()
	FVector_NetQuantize10 Location;

	UPROPERTY()
	FRotator Rotation = FRotator::ZeroRotator;

	UPROPERTY()
	FVector_NetQuantize10 Velocity;

	UPROPERTY()
	uint8 MovementMode = 0;

	UPROPERTY()
	uint8 Flags = 0;
};

/**
 * Movement crumbs on the same timeline as capability crumbs (Hazelight's LeaveMovementCrumb / ConsumeCrumbTrailMovement).
 * The control side samples its transform at SendRate and sends the last Redundancy samples unreliably, tagged with its
 * control epoch; the server checks the sender and the poses against its own simulation and relays them. Remote
 * clients stop the owner's movement simulation and play the samples back at the playback time of that epoch's clock,
 * so activations and poses line up. The server keeps simulating client-controlled pawns with CharacterMovement (pair
 * it with client-authoritative movement); ServerMove keeps flowing.
 * To stop the now redundant ReplicatedMovement stream, call UCapabilityMovementTrail::SuppressReplicatedMovement(this)
 * from the owner's PreReplication override after Super (AActor re-enables the property every frame).
 * Requires a UCapabilityComponent on the owner; inert offline.
 */
UCLASS(ClassGroup = (Capabilities), meta = (BlueprintSpawnableComponent))
class CAPABILITIES_API UCapabilityMovementTrail : public UActorComponent
{
	GENERATED_BODY()

public:
	UCapabilityMovementTrail();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	bool IsTrailActive() const { return bTrailActive; }

	/** Server: the movement mode a client sample may carry (out of range, or custom unless allowed: the server's own). */
	static uint8 SanitizeClientMode(uint8 Mode, uint8 ServerMode, bool bAllowCustom);

	/** Call from the owning actor's PreReplication after Super: disables ReplicatedMovement while the trail drives proxies. */
	static void SuppressReplicatedMovement(AActor* Owner);
	int32 GetBufferedSamples() const { return Samples.Num(); }
	uint16 GetSampleEpoch() const { return SampleEpoch; }

	UPROPERTY(EditAnywhere, Category = "Capability|Network")
	float SendRate = 30.0f;

	/** Samples repeated in every unreliable send, so one lost packet costs nothing. */
	UPROPERTY(EditAnywhere, Category = "Capability|Network")
	int32 Redundancy = 3;

	UPROPERTY(EditAnywhere, Category = "Capability|Network")
	float MaxExtrapolation = 0.1f;

	/** Control side: a move longer than this between two samples is sent as a teleport (snap, no interpolation). */
	UPROPERTY(EditAnywhere, Category = "Capability|Network")
	float TeleportDistance = 500.0f;

	/**
	 * Server: relay MOVE_Custom from a client control side (the game simulates custom modes on remote sides). Off: a
	 * custom (or out-of-range) mode from a client is replaced by the mode the server simulates.
	 */
	UPROPERTY(EditAnywhere, Category = "Capability|Network")
	bool bAllowCustomMovementMode = false;

protected:
	UFUNCTION(Server, Unreliable)
	void ServerSamples(uint16 Epoch, const TArray<FCapabilityMovementSample>& InSamples);

	UFUNCTION(NetMulticast, Unreliable)
	void MulticastSamples(uint16 Epoch, const TArray<FCapabilityMovementSample>& InSamples);

private:
	void Record();
	void Receive(uint16 Epoch, const TArray<FCapabilityMovementSample>& InSamples);
	void Drive();
	void StopDriving();

	UPROPERTY(Transient)
	TObjectPtr<UCapabilityComponent> Capabilities;

	UPROPERTY(Transient)
	TObjectPtr<UCharacterMovementComponent> CharacterMovement;

	TArray<FCapabilityMovementSample> History;
	TArray<FCapabilityMovementSample> Samples;
	/** Control epoch the buffered samples (remote) or the history (control) belong to. */
	uint16 SampleEpoch = 0;
	double NextSendTime = 0.0;
	double NextPoseLogTime = 0.0;
	double NextServerPoseLogTime = 0.0;
	/** Server: last accepted ServerSamples (rate limit, half the send interval). */
	double LastServerSamplesTime = -1.0e9;
	bool bTrailActive = false;
	bool bDriving = false;
};
