// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#pragma once

// The demo's gameplay tags, native so the sample needs no config file. Three families:
//   CapDemo.Capability.*  what a capability is (its CapabilityTags); blockers name these
//   CapDemo.State.*       what is published on the pawn (active tags); requirements read these
//   CapDemo.Input.*       held or axis input in the pawn's input snapshot

#include "NativeGameplayTags.h"

namespace CapDemoTags
{
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Movement);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Movement_Walk);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Movement_Sprint);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Movement_Jump);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Movement_Dash);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Action_Emote);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Status_Stun);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Sense_Ground);

	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Grounded);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Sprinting);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Dashing);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Stunned);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Emoting);

	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Input_Move);
	CAPABILITIESDEMO_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Input_Sprint);
}
